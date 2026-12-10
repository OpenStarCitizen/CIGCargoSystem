#include "pch.h"

#include "Core/CargoSystem.h"
#include <CryCore/Platform/CryLibrary.h>
#include <CrySystem/ISystem.h>
#include <ICIGCargoSystem/ICIGCargoSystemCVars.h>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <ICIGCargoSystem/ResourceContainerUtilities.h>

IEntityComponentResourceContainer::SGlobalState* g_pResourceContainerGlobalState = nullptr;
SCIGCargoSystemCVars* g_pCargoSystemCVars = nullptr;
CCargoSystem* g_pCargoSystem = nullptr;

extern "C" ICargoSystem* InitializeModule_CIGCargoSystem(ISystem* pSystem, const SSystemInitParams& initParams)
{
	g_pResourceContainerGlobalState = new(std::nothrow) IEntityComponentResourceContainer::SGlobalState();
	RegisterPerModuleGlobalsInCrySystem(pSystem, "CIGCargoSystem", EStarEngineModule::CIGCargoSystem, false);
	g_pCargoSystemCVars = new(std::nothrow) SCIGCargoSystemCVars();
	g_pCargoSystemCVars->RegisterCVars();
	ResourceContainerUtilities::RegisterCvars();
	g_pCargoSystem = new(std::nothrow) CCargoSystem();
	g_pCargoSystem->Initialize();
	return g_pCargoSystem;
}
