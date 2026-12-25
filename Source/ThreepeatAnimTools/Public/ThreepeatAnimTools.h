// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"

/** Log category for all Tatools output. Debug detail is logged at Verbose; enable with "Log LogTatools Verbose". */
THREEPEATANIMTOOLS_API DECLARE_LOG_CATEGORY_EXTERN(LogTatools, Log, All);

class FThreepeatAnimToolsModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/** Adds the Tatools section to the level editor's Tools menu. */
	void RegisterMenus();
};
