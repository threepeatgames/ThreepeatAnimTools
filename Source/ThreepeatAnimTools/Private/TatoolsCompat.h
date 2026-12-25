// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "Runtime/Launch/Resources/Version.h"

/**
 * Engine-version compatibility helpers.
 *
 * Tatools is maintained on a single branch and built for every supported engine
 * version (see Scripts/engines.json). When an engine release changes an API we use,
 * guard the difference here or inline with TATOOLS_UE_AT_LEAST instead of creating a
 * per-engine branch:
 *
 *   #if TATOOLS_UE_AT_LEAST(5, 8)
 *       NewApiCall();
 *   #else
 *       OldApiCall();
 *   #endif
 */
#define TATOOLS_UE_AT_LEAST(Major, Minor) \
	((ENGINE_MAJOR_VERSION > (Major)) || (ENGINE_MAJOR_VERSION == (Major) && ENGINE_MINOR_VERSION >= (Minor)))

/** The type and role of a control. 5.9 moved these out of FRigControlElement::Settings. */
#if TATOOLS_UE_AT_LEAST(5, 9)
	#define TATOOLS_CONTROL_SETTINGS(Hierarchy, Element) ((Hierarchy).GetControlSettingsTopology(Element))
#else
	#define TATOOLS_CONTROL_SETTINGS(Hierarchy, Element) ((Element)->Settings)
#endif
