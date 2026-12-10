#include "pch.h"
#include <ICIGCargoSystem/ICIGCargoSystemCVars.h>

#include <CrySystem/IConsole.h>
#include <CrySystem/ISystem.h>

void SCIGCargoSystemCVars::RegisterCVars()
{
	REGISTER_CVAR2("g_cargo.debugLevel", &g_cargo.debugLevel, 1, VF_BADGECHECK, "Enable more debugging functionality.");
	REGISTER_CVAR2("g_cargo.featureLevel", &g_cargo.featureLevel, 0, VF_DEDI_ONLY, "enable unstable features.");
	REGISTER_CVAR2("g_cargo.validateDefaultCargoContainers", &g_cargo.validateDefaultCargoContainers, 0, VF_DEV_ONLY, "On boot will log a survey of default containers to help find setup issues.");
	REGISTER_CVAR2("g_cargo.maxCargoBoxDebris", &g_cargo.maxCargoBoxDebris, 100, VF_DEDI_ONLY, "Maximum number of cargo boxes allowed to be left after vehicle destruction. Note, this will be split up proportionately across all the cargo grids attached to the ship");
	REGISTER_CVAR2("g_cargo.ratioCargoDebrisDetached", &g_cargo.ratioCargoDebrisDetached, 0.5f, VF_DEDI_ONLY, "Ratio (0.0 - 1.0) of cargo detached on vehicle destruction, the remaining stay attached to the cargo grid. Note: This is applied after the cargo box destruction step, so this is a percentage of the *remaining* cargo boxes.");
	REGISTER_CVAR2("g_cargo.testPackingOnBoot", &g_cargo.testPackingOnBoot, 0, VF_DEV_ONLY, "On boot will run the cargo packing unit tests and CigTrace an error if they failed.");
	REGISTER_CVAR2("g_cargo.useWarehouseEDS", &g_cargo.useWarehouseEDS, 1, VF_DEV_ONLY, "use warehouse entity document instead of free form variables.");
	REGISTER_CVAR2("g_cargo.shipCargoManifestOverride", &g_cargo.shipCargoManifestOverride, nullptr, VF_DEV_ONLY, "Cargo manifest to use on spawn for ship.");
	REGISTER_CVAR2("g_cargo.blockManifestInitialization", &g_cargo.blockManifestInitialization, 0, VF_DEV_ONLY, "If 1, the cargo controller will think that not all cargo grid are open, until it's set to 0.");
	REGISTER_CVAR2("g_cargo.enforceMaxPermittedSizeForCargoGrid", &g_cargo.enforceMaxPermittedSizeForCargoGrid, g_cargo.enforceMaxPermittedSizeForCargoGrid, VF_WHITELIST_SERVICE, "If 1, the cargo packing will limit the size of item that can go on a cargo grid based on the record setting.");
	REGISTER_CVAR2("g_cargo.logRuntimeEntityBounds", &g_cargo.logRuntimeEntityBounds, g_cargo.logRuntimeEntityBounds, VF_WHITELIST_SERVICE, "If 0, item without pre-determined local bounds will try to determine them at runtime. If 1, local bounds will always be determined at runtime. If 2, item  local bounds will never be determined at runtime.");
	REGISTER_CVAR2("g_cargo.logRuntimeEntityBoundsHistoryLength", &g_cargo.logRuntimeEntityBoundsHistoryLength, g_cargo.logRuntimeEntityBoundsHistoryLength, VF_WHITELIST_SERVICE, "Represent the length of the vector of recently logged items bounds.");
	REGISTER_CVAR2("g_cargo.forceRandomBeta", &g_cargo.forceRandomBeta, g_cargo.forceRandomBeta, VF_WHITELIST_SERVICE, "Force the cargo system to use the random beta instead of random");
}
