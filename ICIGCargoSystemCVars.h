#pragma once

#include <CryCore/BaseTypes.h>

struct SCargoDebugCVars
{
	int debugLevel = 0;
	int featureLevel = 0;
	int validateDefaultCargoContainers = 0;
	int maxCargoBoxDebris = 50;
	float ratioCargoDebrisDetached = 0.5f;
	int testPackingOnBoot = 0;
	int useWarehouseEDS = 0;
	int blockManifestInitialization = 0;
	const char* shipCargoManifestOverride = nullptr;
	int enforceMaxPermittedSizeForCargoGrid = 0;
	int logRuntimeEntityBounds = 1;
	int logRuntimeEntityBoundsHistoryLength = 250;
	int forceRandomBeta = 1;
};

struct SCIGCargoSystemCVars
{
	~SCIGCargoSystemCVars() = default;

	void RegisterCVars();
	void UnregisterCVars();

	SCargoDebugCVars g_cargo;
};

extern SCIGCargoSystemCVars* g_pCargoSystemCVars;
