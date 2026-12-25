// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsRigSnapshot.h"
#include "Core/TatoolsLayout.h"
#include "TatoolsCompat.h"
#include "TatoolsSequencerUtils.h"
#include "ThreepeatAnimTools.h"

#include "AssetCompilingManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/Base64.h"
#include "PreviewScene.h"
#include "ReferenceSkeleton.h"
#include "RenderingThread.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rigs/RigHierarchy.h"
#include "TextureResource.h"
#include "UnrealClient.h"

#define LOCTEXT_NAMESPACE "TatoolsRigSnapshot"

namespace TatoolsPrivate
{
	/** Longest side of a stored picture. Keeps preset files around a megabyte. */
	static constexpr int32 MaxPictureSize = 1400;

	static bool StorePicture(int32 Width, int32 Height, const TArray<FColor>& Pixels, FTatoolsPickerPreset& Preset)
	{
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
		if (Png.Num() == 0)
		{
			return false;
		}
		Preset.BackgroundPng = FBase64::Encode(Png.GetData(), uint32(Png.Num()));
		return true;
	}

	/** Scales a picture down if needed, stores it, and fits it into the preset's background area. */
	static bool StoreScaledPicture(int32 Width, int32 Height, TArray<FColor> Pixels, FTatoolsPickerPreset& Preset, FString& OutError, int32 MaxSize = MaxPictureSize)
	{
		if (Width <= 0 || Height <= 0 || Pixels.Num() != Width * Height)
		{
			OutError = LOCTEXT("MsgThePictureIsEmpty", "The picture is empty.").ToString();
			return false;
		}
		const double Scale = FMath::Min(1.0, double(MaxSize) / FMath::Max(Width, Height));
		if (Scale < 1.0)
		{
			const int32 NewWidth = FMath::Max(1, FMath::RoundToInt32(Width * Scale));
			const int32 NewHeight = FMath::Max(1, FMath::RoundToInt32(Height * Scale));
			TArray<FColor> Scaled;
			Scaled.SetNumUninitialized(NewWidth * NewHeight);
			FImageUtils::ImageResize(Width, Height, Pixels, NewWidth, NewHeight, Scaled, false);
			Pixels = MoveTemp(Scaled);
			Width = NewWidth;
			Height = NewHeight;
		}
		for (FColor& Pixel : Pixels)
		{
			Pixel.A = 255;
		}
		if (!StorePicture(Width, Height, Pixels, Preset))
		{
			OutError = LOCTEXT("MsgThePictureCouldNotBeCompressed", "The picture could not be compressed.").ToString();
			return false;
		}
		// Keep the picture's shape inside the area the old background used.
		const FVector2D Center = Preset.BackgroundPosition + Preset.BackgroundSize * 0.5;
		const double Fit = FMath::Min(Preset.BackgroundSize.X / Width, Preset.BackgroundSize.Y / Height);
		Preset.BackgroundSize = FVector2D(Width, Height) * Fit;
		Preset.BackgroundPosition = Center - Preset.BackgroundSize * 0.5;
		return true;
	}

	/** Maps the character's own space to picture pixels, seen straight on. */
	struct FView
	{
		FVector Center = FVector::ZeroVector;
		/** Direction the camera looks in. */
		FVector Forward = FVector(0, -1, 0);
		FVector Right = FVector(1, 0, 0);
		FVector Up = FVector(0, 0, 1);
		double OrthoWidth = 200.0;
		/** From the center to the camera. */
		double Distance = 1000.0;
		int32 Width = 0;
		int32 Height = 0;

		FVector2D Project(const FVector& Point) const
		{
			const FVector Delta = Point - Center;
			const double PixelsPerUnit = Width / OrthoWidth;
			return FVector2D(Width * 0.5 + FVector::DotProduct(Delta, Right) * PixelsPerUnit, Height * 0.5 - FVector::DotProduct(Delta, Up) * PixelsPerUnit);
		}
	};

	static FView MakeView(const TArray<FVector>& Points, ESnapshotView View, int32 Width, int32 Height)
	{
		FView Result;
		Result.Width = Width;
		Result.Height = Height;
		// Unreal characters face +Y in their own space.
		switch (View)
		{
		case ESnapshotView::Front: Result.Forward = FVector(0, -1, 0); break;
		case ESnapshotView::Back: Result.Forward = FVector(0, 1, 0); break;
		case ESnapshotView::Left: Result.Forward = FVector(-1, 0, 0); break;
		case ESnapshotView::Right: Result.Forward = FVector(1, 0, 0); break;
		case ESnapshotView::Corner: Result.Forward = FVector(-0.6, -0.7, -0.4).GetSafeNormal(); break;
		default: break;
		}
		Result.Right = FVector::CrossProduct(FVector::UpVector, Result.Forward).GetSafeNormal();
		Result.Up = FVector::CrossProduct(Result.Forward, Result.Right);
		FBox Bounds(ForceInit); // As seen from the camera.
		for (const FVector& Point : Points)
		{
			Bounds += FVector(FVector::DotProduct(Point, Result.Forward), FVector::DotProduct(Point, Result.Right), FVector::DotProduct(Point, Result.Up));
		}
		const FVector Center = Bounds.GetCenter(), Size = Bounds.GetSize();
		Result.Center = Result.Forward * Center.X + Result.Right * Center.Y + Result.Up * Center.Z;
		Result.OrthoWidth = FMath::Max3(Size.Y * 1.12, Size.Z * 1.08 * Width / Height, 1.0);
		Result.Distance = FMath::Max(1000.0, Size.X * 0.5 + 100.0); // Outside of long characters too.
		return Result;
	}

	static void BlendPixel(TArray<FColor>& Pixels, int32 Width, int32 Height, int32 X, int32 Y, const FLinearColor& Color, double Alpha)
	{
		if (X < 0 || Y < 0 || X >= Width || Y >= Height || Alpha <= 0.0)
		{
			return;
		}
		FColor& Pixel = Pixels[Y * Width + X];
		const FColor Target = Color.ToFColor(true);
		Pixel.R = uint8(FMath::Lerp(double(Pixel.R), double(Target.R), Alpha));
		Pixel.G = uint8(FMath::Lerp(double(Pixel.G), double(Target.G), Alpha));
		Pixel.B = uint8(FMath::Lerp(double(Pixel.B), double(Target.B), Alpha));
	}

	/** Anti-aliased line with round ends. A line with no length is a dot. */
	static void DrawLine(TArray<FColor>& Pixels, int32 Width, int32 Height, const FVector2D& A, const FVector2D& B, double Radius, const FLinearColor& Color, double Opacity)
	{
		const int32 MinX = FMath::Max(0, FMath::FloorToInt32(FMath::Min(A.X, B.X) - Radius - 1));
		const int32 MaxX = FMath::Min(Width - 1, FMath::CeilToInt32(FMath::Max(A.X, B.X) + Radius + 1));
		const int32 MinY = FMath::Max(0, FMath::FloorToInt32(FMath::Min(A.Y, B.Y) - Radius - 1));
		const int32 MaxY = FMath::Min(Height - 1, FMath::CeilToInt32(FMath::Max(A.Y, B.Y) + Radius + 1));
		const FVector2D Along = B - A;
		const double LengthSquared = Along.SizeSquared();
		for (int32 Y = MinY; Y <= MaxY; ++Y)
		{
			for (int32 X = MinX; X <= MaxX; ++X)
			{
				const FVector2D Point(X + 0.5, Y + 0.5);
				const double T = LengthSquared < 1e-6 ? 0.0 : FMath::Clamp(FVector2D::DotProduct(Point - A, Along) / LengthSquared, 0.0, 1.0);
				const double Distance = FVector2D::Distance(Point, A + Along * T);
				BlendPixel(Pixels, Width, Height, X, Y, Color, Opacity * FMath::Clamp(Radius + 0.5 - Distance, 0.0, 1.0));
			}
		}
	}

	/** Helper bones clutter the drawing and are not something an animator thinks in. */
	static bool IsHelperBone(const FString& Name)
	{
		if (Name.StartsWith(TEXT("ik_")) || Name == TEXT("interaction") || Name == TEXT("center_of_mass"))
		{
			return true;
		}
		// The second and third row are the muscle and knuckle bones of a MetaHuman.
		static const TCHAR* const Parts[] = {
			TEXT("twist"), TEXT("correct"), TEXT("weapon"), TEXT("facial"), TEXT("_bck"), TEXT("_fwd"), TEXT("_half"), TEXT("bulge"), TEXT("slide"),
			TEXT("_in_"), TEXT("_out_"), TEXT("_inn_"), TEXT("_inner"), TEXT("_outer"), TEXT("_side_"), TEXT("_knee"), TEXT("bicep"), TEXT("tricep"),
			TEXT("_scap"), TEXT("_pec_"), TEXT("latissimus"), TEXT("_palm"), TEXT("_mcp"), TEXT("_pip"), TEXT("_dip") };
		for (const TCHAR* Part : Parts)
		{
			if (Name.Contains(Part))
			{
				return true;
			}
		}
		return false;
	}

	static void DrawSkeleton(TArray<FColor>& Pixels, const FView& View, const FReferenceSkeleton& Skeleton)
	{
		const int32 NumBones = Skeleton.GetNum();
		TArray<FTransform> Pose;
		TArray<int32> DrawnParent; // Nearest parent that is drawn, so skipping a helper bone leaves no gap.
		Pose.SetNum(NumBones);
		DrawnParent.Init(INDEX_NONE, NumBones);
		const double Scale = View.Height / 900.0;

		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			const int32 Parent = Skeleton.GetParentIndex(Bone);
			Pose[Bone] = Parent == INDEX_NONE ? Skeleton.GetRefBonePose()[Bone] : Skeleton.GetRefBonePose()[Bone] * Pose[Parent];
			if (Parent == INDEX_NONE)
			{
				continue; // The root sits on the floor. A line from it to the hips says nothing.
			}
			const int32 From = DrawnParent[Parent] == INDEX_NONE ? Parent : DrawnParent[Parent];
			if (IsHelperBone(Skeleton.GetBoneName(Bone).ToString().ToLower()))
			{
				DrawnParent[Bone] = From;
				continue;
			}
			DrawnParent[Bone] = Bone;
			const FVector2D End = View.Project(Pose[Bone].GetLocation());
			if (Skeleton.GetParentIndex(From) != INDEX_NONE)
			{
				DrawLine(Pixels, View.Width, View.Height, View.Project(Pose[From].GetLocation()), End, 1.4 * Scale, FLinearColor(0.25f, 0.75f, 1.f), 0.75);
			}
			DrawLine(Pixels, View.Width, View.Height, End, End, 3.0 * Scale, FLinearColor(1.f, 0.85f, 0.3f), 0.9);
		}
	}

	/** The meshes that make up the character. Separate heads and clothes share the body's space. */
	static TArray<const USkeletalMeshComponent*> GetParts(const FRigInfo& Rig)
	{
		TInlineComponentArray<USkeletalMeshComponent*> All;
		if (const AActor* Actor = Rig.GetActor())
		{
			Actor->GetComponents(All);
		}
		All.AddUnique(Rig.Mesh.Get());
		TArray<const USkeletalMeshComponent*> Result;
		for (const USkeletalMeshComponent* Part : All)
		{
			if (Part && Part->GetSkeletalMeshAsset() && (Part == Rig.Mesh.Get() || Part->IsVisible()))
			{
				Result.Add(Part);
			}
		}
		return Result;
	}

	/** The shape of the character. The bounds of a mesh are often much larger, which would make the character small. */
	static TArray<FVector> GetPoints(const FRigInfo& Rig)
	{
		TArray<FVector> Points;
		for (const USkeletalMeshComponent* Part : GetParts(Rig)) // The body of a MetaHuman stops at the neck. Its head and clothes are other meshes.
		{
			const int32 NumBefore = Points.Num();
			const FSkeletalMeshModel* Model = Part->GetSkeletalMeshAsset()->GetImportedModel();
			if (Model && Model->LODModels.Num() > 0)
			{
				for (const FSkelMeshSection& Section : Model->LODModels[0].Sections)
				{
					const int32 Step = FMath::Max(1, Section.SoftVertices.Num() / 2000); // Plenty for the outline.
					for (int32 Index = 0; Index < Section.SoftVertices.Num(); Index += Step)
					{
						Points.Add(FVector(Section.SoftVertices[Index].Position));
					}
				}
			}
			if (Points.Num() == NumBefore)
			{
				const FBox Box = Part->GetSkeletalMeshAsset()->GetBounds().GetBox();
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					Points.Add(FVector(Corner & 1 ? Box.Max.X : Box.Min.X, Corner & 2 ? Box.Max.Y : Box.Min.Y, Corner & 4 ? Box.Max.Z : Box.Min.Z));
				}
			}
		}
		return Points;
	}

	static bool RenderCharacter(const FRigInfo& Rig, const FView& View, TArray<FColor>& OutPixels, FString& OutError)
	{
		// A private scene: nothing in the level changes, and level lighting and set dressing stay out of the picture.
		FPreviewScene Scene(FPreviewScene::ConstructionValues().SetCreatePhysicsScene(false).SetTransactional(false));
		Scene.SetLightDirection(FRotator(-40.0, View.Forward.Rotation().Yaw + 22.5, 0.0)); // From over the camera's shoulder.

		for (const USkeletalMeshComponent* Part : GetParts(Rig))
		{
			USkeletalMeshComponent* Copy = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Copy->SetSkeletalMesh(Part->GetSkeletalMeshAsset());
			for (int32 Material = 0; Material < Part->GetNumMaterials(); ++Material)
			{
				Copy->SetMaterial(Material, Part->GetMaterial(Material));
			}
			Copy->SetForcedLOD(1);
			Copy->bForceMipStreaming = true;
			Scene.AddComponent(Copy, FTransform::Identity);
		}

		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Target->ClearColor = FLinearColor(0.012f, 0.014f, 0.02f, 1.f);
		Target->InitCustomFormat(View.Width, View.Height, PF_B8G8R8A8, false);
		Target->UpdateResourceImmediate(true);

		USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Camera->bCaptureEveryFrame = false;
		Camera->bCaptureOnMovement = false;
		Camera->ProjectionType = ECameraProjectionMode::Orthographic;
		Camera->OrthoWidth = float(View.OrthoWidth);
		Camera->TextureTarget = Target;
		Camera->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
		Camera->ShowFlags.SetMotionBlur(false);
		Camera->ShowFlags.SetFog(false);
		Camera->ShowFlags.SetAtmosphere(false);
		Camera->PostProcessSettings.bOverride_AutoExposureMethod = true;
		Camera->PostProcessSettings.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
		Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
		Camera->PostProcessBlendWeight = 1.f;
		Scene.AddComponent(Camera, FTransform(View.Forward.Rotation(), View.Center - View.Forward * View.Distance));

		// Without this the first picture of a new character comes out in the grey default material.
		FAssetCompilingManager::Get().FinishAllCompilation();
		FlushRenderingCommands();
		// The first capture asks for textures, the second one has them.
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			Scene.GetWorld()->SendAllEndOfFrameUpdates();
			Camera->CaptureScene();
			FlushRenderingCommands();
		}

		FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
		const bool bRead = Resource && Resource->ReadPixels(OutPixels) && OutPixels.Num() == View.Width * View.Height;
		if (!bRead)
		{
			OutError = LOCTEXT("MsgThePictureCouldNotBeRendered", "The picture could not be rendered.").ToString();
		}
		for (FColor& Pixel : OutPixels)
		{
			Pixel.A = 255;
		}
		return bRead;
	}

	static FLinearColor GetSideColor(TatoolsCore::ESide Side)
	{
		return Side == TatoolsCore::ESide::Left ? FLinearColor(0.03f, 0.2f, 0.75f, 0.85f)
			: Side == TatoolsCore::ESide::Right ? FLinearColor(0.7f, 0.06f, 0.05f, 0.85f)
			: FLinearColor(0.75f, 0.35f, 0.02f, 0.85f);
	}

	/** Whether a control has a shape to click. Channels, switches and sliders do not get a button over the body. */
	static bool IsBodyControl(const URigHierarchy& Hierarchy, const FRigElementKey& Key)
	{
		const FRigControlElement* Element = Hierarchy.Find<FRigControlElement>(Key);
		if (!Element || TATOOLS_CONTROL_SETTINGS(Hierarchy, Element).AnimationType != ERigControlAnimationType::AnimationControl)
		{
			return false;
		}
		const ERigControlType Type = TATOOLS_CONTROL_SETTINGS(Hierarchy, Element).ControlType;
		return Type != ERigControlType::Bool && Type != ERigControlType::Integer && Type != ERigControlType::Float && Type != ERigControlType::ScaleFloat;
	}

	static TatoolsCore::FLayoutBox GetButtonBox(const URigHierarchy& Hierarchy, const FRigElementKey& Key, const FView& View, const FTatoolsPickerPreset& Preset)
	{
		const FVector2D Pixel = View.Project(Hierarchy.GetInitialGlobalTransform(Key).GetLocation());
		const FVector2D Position = Preset.BackgroundPosition + Pixel * Preset.BackgroundSize / FVector2D(View.Width, View.Height);
		return { Position.X, Position.Y, 22.0, 22.0 };
	}

	static FView PickView(const TArray<FVector>& Points, const URigHierarchy& Hierarchy, const FTatoolsPickerPreset& Preset, int32 Width, int32 Height)
	{
		TArray<FView> Views;
		std::vector<int> Overlaps;
		for (const ESnapshotView Kind : { ESnapshotView::Front, ESnapshotView::Left, ESnapshotView::Corner })
		{
			const FView& View = Views.Add_GetRef(MakeView(Points, Kind, Width, Height));
			std::vector<TatoolsCore::FLayoutBox> Boxes;
			for (const FRigElementKey& Key : Hierarchy.GetAllKeys(false, ERigElementType::Control))
			{
				const TatoolsCore::FControlInfo Info = TatoolsCore::ClassifyControl(TCHAR_TO_UTF8(*Key.Name.ToString()));
				if (IsBodyControl(Hierarchy, Key) && (Info.Digit < 0 || Info.Segment > 3))
				{
					Boxes.push_back(GetButtonBox(Hierarchy, Key, View, Preset));
				}
			}
			Overlaps.push_back(TatoolsCore::CountOverlaps(Boxes));
		}
		UE_LOG(LogTatools, Verbose, TEXT("Buttons that cover each other: %d from the front, %d from the side, %d from the corner."), Overlaps[0], Overlaps[1], Overlaps[2]);
		const FVector Size = FBox(Points).GetSize();
		return Views[int32(TatoolsCore::PickView(Overlaps, Size.X, Size.Y))];
	}

	/** One button per control: finger and toe grids under the picture, everything else over the body. */
	static void PlaceButtons(const URigHierarchy& Hierarchy, const FView& View, FTatoolsPickerPreset& Preset)
	{
		using namespace TatoolsCore;
		// Buttons on other pages, and toggles and sliders, were made by hand. Keep them.
		Preset.Buttons.RemoveAll([](const FTatoolsPickerButton& Button) { return Button.Page.IsEmpty() && Button.Kind == ETatoolsButtonKind::Select; });

		TArray<FTatoolsPickerButton> BodyButtons;
		std::vector<FLayoutBox> Boxes;
		TMap<FString, FTatoolsPickerButton> WholeHands;
		TSet<FIntPoint> UsedCells;

		for (const FRigElementKey& Key : Hierarchy.GetAllKeys(false, ERigElementType::Control))
		{
			if (!IsBodyControl(Hierarchy, Key))
			{
				continue;
			}

			const FControlInfo Info = ClassifyControl(TCHAR_TO_UTF8(*Key.Name.ToString()));
			FTatoolsPickerButton Button;
			Button.Controls.Add(Key.Name);
			Button.Color = GetSideColor(Info.Side);

			if (Info.Digit >= 0 && Info.Segment <= 3)
			{
				// Front view: the character's right hand is on the left of the canvas, thumbs toward the middle.
				const bool bLeft = Info.Side == ESide::Left;
				const double Spacing = Info.bToe ? 26.0 : 38.0;
				const double Middle = Info.bToe ? 90.0 : 330.0;
				const double Column = (2.0 - Info.Digit) * Spacing;
				Button.Position.X = Preset.CanvasSize.X * 0.5 + (bLeft ? Middle - Column : -Middle + Column);
				Button.Position.Y = 965.0 + Info.Segment * Spacing;
				Button.Size = FVector2D(Spacing - 8.0, Spacing - 8.0);
				bool bTaken = false;
				UsedCells.Add(FIntPoint(Button.Position.X, Button.Position.Y), &bTaken);
				if (bTaken)
				{
					// The fingers of a wing, or a second pair of hands. Those go over the body.
					Button.Size = FVector2D(22.0, 22.0);
					BodyButtons.Add(Button);
					Boxes.push_back(GetButtonBox(Hierarchy, Key, View, Preset));
					continue;
				}
				Preset.Buttons.Add(Button);

				const FString Group = FString(bLeft ? TEXT("Left ") : TEXT("Right ")) + (Info.bToe ? TEXT("toes") : TEXT("hand"));
				FTatoolsPickerButton& All = WholeHands.FindOrAdd(Group);
				All.Label = Group;
				All.Color = GetSideColor(Info.Side);
				All.Position = FVector2D(Preset.CanvasSize.X * 0.5 + (bLeft ? Middle : -Middle), 965.0 + 4.0 * Spacing + 8.0);
				All.Size = FVector2D(Info.bToe ? 90.0 : 130.0, 26.0);
				All.Controls.Add(Key.Name);
				continue;
			}

			BodyButtons.Add(Button);
			Boxes.push_back(GetButtonBox(Hierarchy, Key, View, Preset));
		}

		// Controls often share a spot (IK and FK, a control and its offset). Spread them so each can be clicked.
		Declutter(Boxes, Preset.BackgroundSize.X, Preset.BackgroundPosition.Y + Preset.BackgroundSize.Y);
		for (int32 Index = 0; Index < BodyButtons.Num(); ++Index)
		{
			BodyButtons[Index].Position = FVector2D(Boxes[Index].X, Boxes[Index].Y);
			BodyButtons[Index].Size = FVector2D(Boxes[Index].W, Boxes[Index].H);
		}
		Preset.Buttons.Append(BodyButtons);
		for (const TPair<FString, FTatoolsPickerButton>& Pair : WholeHands)
		{
			Preset.Buttons.Add(Pair.Value);
		}
	}

	bool TakeRigSnapshot(const FRigInfo& Rig, const FSnapshotOptions& Options, FTatoolsPickerPreset& Preset, FString& OutError)
	{
		const USkeletalMeshComponent* Component = Rig.Mesh.Get();
		const USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
		const URigHierarchy* Hierarchy = Rig.Rig.IsValid() ? Rig.Rig->GetHierarchy() : nullptr;
		if (!Mesh || !Hierarchy)
		{
			OutError = LOCTEXT("MsgSelectACharacterThatHasA", "Select a character that has a Control Rig in the open Level Sequence.").ToString();
			return false;
		}

		FTatoolsPickerPreset Result = Preset;
		Result.CanvasSize = FVector2D(1000.0, 1200.0);
		Result.BackgroundPosition = FVector2D::ZeroVector;
		Result.BackgroundSize = FVector2D(1000.0, 900.0);
		if (!Options.bPlaceButtons)
		{
			// Keep the layout the buttons were made for.
			Result.CanvasSize = Preset.CanvasSize;
			Result.BackgroundPosition = Preset.BackgroundPosition;
			Result.BackgroundSize = Preset.BackgroundSize;
		}

		const int32 Height = 1080;
		const int32 Width = FMath::Clamp(FMath::RoundToInt32(Height * Result.BackgroundSize.X / FMath::Max(Result.BackgroundSize.Y, 1.0)), 256, 2048);
		const TArray<FVector> Points = GetPoints(Rig);
		const FView View = Options.View == ESnapshotView::Automatic ? PickView(Points, *Hierarchy, Result, Width, Height) : MakeView(Points, Options.View, Width, Height);

		TArray<FColor> Pixels;
		if (!RenderCharacter(Rig, View, Pixels, OutError))
		{
			return false;
		}
		for (FColor& Pixel : Pixels)
		{
			// Dim the body so buttons and skeleton stand out.
			Pixel.R = uint8(Pixel.R * 0.7f);
			Pixel.G = uint8(Pixel.G * 0.7f);
			Pixel.B = uint8(Pixel.B * 0.7f);
		}
		if (Options.bDrawSkeleton)
		{
			DrawSkeleton(Pixels, View, Mesh->GetRefSkeleton());
		}
		if (!StorePicture(Width, Height, Pixels, Result))
		{
			OutError = LOCTEXT("MsgThePictureCouldNotBeCompressed", "The picture could not be compressed.").ToString();
			return false;
		}
		if (Options.bPlaceButtons)
		{
			PlaceButtons(*Hierarchy, View, Result);
		}
		Preset = MoveTemp(Result);
		return true;
	}

	static bool PhotographViewport(FTatoolsPickerPreset& Preset, FString& OutError, int32 MaxSize)
	{
		FViewport* Viewport = GEditor ? GEditor->GetActiveViewport() : nullptr;
		TArray<FColor> Pixels;
		if (!Viewport || !Viewport->ReadPixels(Pixels))
		{
			OutError = LOCTEXT("MsgThereIsNoLevelViewportTo", "There is no level viewport to photograph.").ToString();
			return false;
		}
		return StoreScaledPicture(Viewport->GetSizeXY().X, Viewport->GetSizeXY().Y, MoveTemp(Pixels), Preset, OutError, MaxSize);
	}

	bool TakeViewportSnapshot(FTatoolsPickerPreset& Preset, FString& OutError)
	{
		return PhotographViewport(Preset, OutError, MaxPictureSize);
	}

	bool TakeThumbnail(FString& OutPng, FString& OutError)
	{
		FTatoolsPickerPreset Picture;
		if (!PhotographViewport(Picture, OutError, 192))
		{
			return false;
		}
		OutPng = Picture.BackgroundPng;
		return true;
	}

	bool LoadBackgroundFile(const FString& FilePath, FTatoolsPickerPreset& Preset, FString& OutError)
	{
		FImage Image;
		if (!FImageUtils::LoadImage(*FilePath, Image))
		{
			OutError = FText::Format(LOCTEXT("MsgCouldNotReadAsAPicture", "Could not read {0} as a picture."), FText::FromString(FilePath)).ToString();
			return false;
		}
		Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		const TArrayView64<FColor> View = Image.AsBGRA8();
		TArray<FColor> Pixels(View.GetData(), int32(View.Num()));
		return StoreScaledPicture(Image.SizeX, Image.SizeY, MoveTemp(Pixels), Preset, OutError);
	}
}

#undef LOCTEXT_NAMESPACE
