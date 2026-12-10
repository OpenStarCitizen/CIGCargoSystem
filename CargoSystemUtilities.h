#pragma once

#include <ContainerPacking/ContainerPacking.h>
#include <CryCore/Allocators/TempAllocator.h>
#include <CryCore/CryGUID.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/IEntityClass.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CryGame/IGame.h>
#include <ICIGCargoSystem/CargoUnits.h>
#include <ICIGCargoSystem/Defs/ResourceTypeDatabase_def.inl>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <IGameDll/IEntityComponentDefaultLoadout.h>
#include <IGameDll/IInventoryContainerComponent.h>
#include <IGameDll/IInventoryContainerManager.h>
#include <IGameDll/ItemPortLoadoutParams.h>
#include <vector>

namespace CargoSystemUtilities
{
	template<typename TLoadout>
	SCargoAmount GetCargoCapacityFromLoadout(const TLoadout& loadout)
	{
		SCargoAmount totalCapacity;
		for (const SItemPortItemParams& item : loadout.items)
		{
			const IEntityClass* pItemClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(item.itemClass.c_str());
			if (pItemClass == nullptr)
			{
				continue;
			}

			const SItemDefinition* pItemDef = gEnv->pGame->GetItemDefinitionByClass(pItemClass);
			if (pItemDef != nullptr)
			{
				if (pItemDef->Type == EItemType::CargoGrid)
				{
					const SInventoryContainerComponentParams* pContainerCompParams =
						pItemClass->GetComponentParams<SInventoryContainerComponentParams>(IInventoryContainerComponent::GetClassComponentId());
					if (pContainerCompParams != nullptr)
					{
						const SInventoryContainerDef* pContainerDef = pContainerCompParams->m_containerParams.Get();
						int64 capacityMicroSCU = pContainerDef != nullptr ? pContainerDef->GetCapacity() : 0;
						totalCapacity += SMicroCargoUnit(capacityMicroSCU);
					}
				}

				if (pItemDef->Type == EItemType::Container && pItemDef->SubType == EItemSubType::Cargo)
				{
					const SResourceContainerParams* pResourceContainerParams =
						pItemClass->GetComponentParams<SResourceContainerParams>(IEntityComponentResourceContainer::GetClassComponentId());
					if (pResourceContainerParams != nullptr)
					{
						int64 capacityMicroSCU = pResourceContainerParams->capacity->GetMicroCargoUnits();
						totalCapacity += SMicroCargoUnit(capacityMicroSCU);
					}
				}
			}

			if (pItemClass->ContainsComponent(IEntityComponentDefaultLoadout::GetClassComponentId()))
			{
				const SEntityComponentDefaultLoadoutParams* pDefaultLoadoutParams =
					pItemClass->GetComponentParams<SEntityComponentDefaultLoadoutParams>(IEntityComponentDefaultLoadout::GetClassComponentId());
				if (pDefaultLoadoutParams != nullptr && pDefaultLoadoutParams->loadoutParams != nullptr)
				{
					SItemPortLoadoutParams classLoadout;
					std::vector<EItemType, TempAllocator<EItemType>> itemTypeWhitelist;
					pDefaultLoadoutParams->loadoutParams->GeneratePortLoadoutParams(
						classLoadout,
						nullptr,
						false,
						0,
						false,
						itemTypeWhitelist);
					totalCapacity += GetCargoCapacityFromLoadout(classLoadout);
				}
			}

			if (!item.items.empty())
			{
				SItemPortLoadoutParams nestedLoadout;
				nestedLoadout.items.reserve(item.items.size());
				nestedLoadout.items = item.items;
				totalCapacity += GetCargoCapacityFromLoadout(nestedLoadout);
			}
		}

		return totalCapacity;
	}

	CryGUID GetMissionIdFromCargoItem(const ContainerPacking::SItem& rCargoEntry, const SInventoryContainerManagerEntry& entryData);
	uint8 FindBoxSize(const IEntityClass* pItemClass);
}
