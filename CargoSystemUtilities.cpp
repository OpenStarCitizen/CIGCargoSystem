#include "pch.h"
#include <ICIGCargoSystem/CargoSystemUtilities.h>

#include <ContainerPacking/ContainerPacking.h>
#include <CryCore/Assert/CryAssert.h>
#include <CryCore/Tracing/CigTrace.h>
#include <CryEntitySystem/IEntityClass.h>
#include <CryEntitySystem/IEntitySnapshot.h>
#include <CrySerialization/SerializedJson.h>
#include <ICIGCargoSystem/Defs/ResourceTypeDatabase_def.inl>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <IGameDll/InventoryGamePersistentData.h>

namespace CargoSystemUtilities
{
	CryGUID GetMissionIdFromCargoItem(const ContainerPacking::SItem& rCargoEntry, const SInventoryContainerManagerEntry& entryData)
	{
		CryGUID missionId = CryGUID::Null();
		if (rCargoEntry.creationRequest.pSnapshot != nullptr)
		{
			if (rCargoEntry.creationRequest.pSnapshot->Has("smlc.missionItem"))
			{
				rCargoEntry.creationRequest.pSnapshot->Get("smlc.missionItem", missionId);
			}
		}
		else
		{
			SInventoryGamePersistentData gameData(entryData.gamePersistentData);
			if (gameData.Has("smlc.missionItem"))
			{
				gameData.Get("smlc.missionItem", missionId);
			}
		}

		return missionId;
	}

	uint8 FindBoxSize(const IEntityClass* pItemClass)
	{
		if (pItemClass == nullptr)
		{
			return static_cast<uint8>(ContainerPacking::EBoxSCUSize::None);
		}

		if (!pItemClass->ContainsComponent(IEntityComponentResourceContainer::GetClassComponentId()))
		{
			CigTraceError(
				"CargoSystemUtilities::FindBoxSize",
				"Item class [$$] does not have a resource container",
				cigTraceFld_Name(pItemClass->GetName()));
			return static_cast<uint8>(ContainerPacking::EBoxSCUSize::None);
		}

		const SResourceContainerParams* pResourceContainerParams =
			pItemClass->GetComponentParams<SResourceContainerParams>(IEntityComponentResourceContainer::GetClassComponentId());
		CRY_ASSERT(pResourceContainerParams);

		const int64 capacityMicroSCU = pResourceContainerParams->capacity->GetMicroCargoUnits();
		for (uint8 boxSize = static_cast<uint8>(ContainerPacking::EBoxSCUSize::One);
			boxSize < static_cast<uint8>(ContainerPacking::EBoxSCUSize::NumBoxSCUSizes);
			++boxSize)
		{
			if (capacityMicroSCU == ContainerPacking::s_boxVolumesMicroSCU[boxSize])
			{
				return boxSize;
			}
		}

		return static_cast<uint8>(ContainerPacking::EBoxSCUSize::None);
	}
}
