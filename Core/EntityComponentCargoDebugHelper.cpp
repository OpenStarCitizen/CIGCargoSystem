#include "pch.h"
#include "Core/EntityComponentCargoDebugHelper.h"

#include <CigServices/ICIGServices.h>
#include <CryCore/Events/LoadingPlatformEvents.h>
#include <CryCore/Logging/CigTrace.h>
#include <CryEntitySystem/IEntityClass.h>
#include <CryEntitySystem/IEntitySnapshot.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CryEntitySystem/ISerializedComponent.h>
#include <CryEntitySystem/IZoneSystem.h>
#include <CryGame/IGame.h>
#include <CryGame/IGameFramework.h>
#include <CryGame/ISolarSystem.h>
#include <CryGame/Items/SItemType.h>
#include <CryGame/Vehicles/ILandingArea.h>
#include <CryGame/Vehicles/IVehicle.h>
#include <EntityDocument/EntityDocumentVehicleState.h>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <ICIGUI/IAttachableComponent.h>
#include <IEntityDocumentService.h>
#include <Inventory/IStowContextAPI.h>
#include <algorithm>

const char* SCargoDebugHelperParams::GetInheritsFromName() const
{
	return InheritsFromName();
}

const CStringHash SCargoDebugHelperParams::InheritsFromNameHash()
{
	return SDataCoreComponentParams::TypeNameHash();
}

const CStringHash SCargoDebugHelperParams::GetInheritsFromNameHash() const
{
	return InheritsFromNameHash();
}

CIGInplaceTrie<EComponentTypeIndex>::SEntry SCargoDebugHelperParams::GetComponentIdFromRecord() const
{
	return gEnv->pEntityComponentSystem->GetComponentId("EntityComponentCargoDebugHelper");
}

const char* SCargoDebugHelperParams::GetTypeName() const
{
	return TypeName();
}

const CStringHash SCargoDebugHelperParams::TypeNameHash()
{
	static CStringHash hashId(TypeName());
	return hashId;
}

const CStringHash SCargoDebugHelperParams::GetTypeNameHash() const
{
	return TypeNameHash();
}

void SCargoDebugHelperParams::Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
{
	static SRecordCreator<SCargoDebugHelperParams> creator;
	static SDataCoreFieldDesc defs[1] = { {} };
	pDC->RegisterStruct(typeName, &creator, defs, 0u, "DataForgeComponentParams", bDoPostLoad, sizeof(SCargoDebugHelperParams));
}

struct EntityComponentCargoDebugHelperAutoRegComponent : public SAutoRegisterDataCoreComponent
{
	virtual void RegisterComponent() override
	{
		static SComponentCreator<CEntityComponentCargoDebugHelper> _creator(32);
		IComponent::RegisterComponentFactory(&_creator);
	}

	virtual void RegisterParams() override
	{
		CRY_ASSERT_MESSAGE(IDataCoreStructureAutoRegister::IsRegistering(), "Datacore Structs must be registered using DC_DECLARE_AUTO_REGISTER macro block!");
		CRY_ASSERT_MESSAGE(GetISystem() && GetISystem()->GetIDataCore(), "Modules loaded before Datacore (including CryCommon) cannot use DC_DECLARE_AUTO_REGISTER. Please register struct in appropriate module");
		IDataCore* pDC = gEnv->pSystem->GetIDataCore();
		SCargoDebugHelperParams::Register("CargoDebugHelperParams", pDC, false);
	}
};

static EntityComponentCargoDebugHelperAutoRegComponent g__EntityComponentCargoDebugHelperAutoRegComponent;

CEntityComponentCargoDebugHelper::CEntityComponentCargoDebugHelper()
	: m_rmSvRequestAddResources(this, &CEntityComponentCargoDebugHelper::SvRequestAddResources)
	, m_rmSvRequestCreateEntities(this, &CEntityComponentCargoDebugHelper::SvRequestCreateEntities)
	, m_rmSvRequestRemoveResources(this, &CEntityComponentCargoDebugHelper::SvRequestRemoveResources)
	, m_rmSvRequestDestroyEntities(this, &CEntityComponentCargoDebugHelper::SvRequestDestroyEntities)
	, m_rmSvRequestModifyEntities(this, &CEntityComponentCargoDebugHelper::SvRequestModifyEntities)
	, m_rmSvRequestPlayerVehicleList(this, &CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList)
	, m_rmClRequestPlayerVehicleList(this, &CEntityComponentCargoDebugHelper::ClResponsePlayerVehicleList)
	, m_rmSvRequestEntityResources(this, &CEntityComponentCargoDebugHelper::SvRequestEntityResources)
	, m_rmClRequestEntityResources(this, &CEntityComponentCargoDebugHelper::ClResponseEntityResources)
	, m_rmSvRequestWarehouseOrder(this, &CEntityComponentCargoDebugHelper::SvRequestWarehouseOrder)
	, m_rmSvRequestRemoveWarehouseOrder(this, &CEntityComponentCargoDebugHelper::SvRequestRemoveWarehouseOrder)
	, m_rmSvRequestRemoveAllWarehouseOrders(this, &CEntityComponentCargoDebugHelper::SvRequestRemoveAllWarehouseOrders)
	, m_rmSvRequestBeginWarehouseOrder(this, &CEntityComponentCargoDebugHelper::SvRequestBeginWarehouseOrder)
	, m_rmSvRequestStopWarehouseOrder(this, &CEntityComponentCargoDebugHelper::SvRequestStopWarehouseOrder)
	, m_rmSvRequestWarehouseInventory(this, &CEntityComponentCargoDebugHelper::SvRequestWarehouseInventory)
	, m_rmClResponseWarehouseInventory(this, &CEntityComponentCargoDebugHelper::ClResponseWarehouseInventory)
	, m_rmSvRequestOpenLoadingPlatform(this, &CEntityComponentCargoDebugHelper::SvRequestOpenLoadingPlatform)
	, m_rmSvRequestCloseLoadingPlatform(this, &CEntityComponentCargoDebugHelper::SvRequestCloseLoadingPlatform)
	, m_rmSvRequestSpawnVehicleInLoadingPlatform(this, &CEntityComponentCargoDebugHelper::SvRequestSpawnVehicleInLoadingPlatform)
	, m_requestInProgress(false)
{
}

void CEntityComponentCargoDebugHelper::PostInitialize()
{
	TComponentPtr<ISerializedComponent> pSerializedComponent = QueryComponent<ISerializedComponent>();
	if (!pSerializedComponent)
	{
		CryFatalError("CEntityComponentCargoInterface requires a serialized component.");
	}

	const ESerializedRemoteMethodDirection serverDirection = static_cast<ESerializedRemoteMethodDirection>(2);
	const ESerializedRemoteMethodDirection clientDirection = ESerializedRemoteMethodDirection::Multicast;
	const ESerializedRemoteMethodLocal localMode = ESerializedRemoteMethodLocal::IfSinglePlayer;

	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestAddResources, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestAddResources"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestCreateEntities, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestCreateEntities"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestRemoveResources, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestRemoveResources"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestDestroyEntities, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestDestroyEntities"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestModifyEntities, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestModifyEntities"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestPlayerVehicleList, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestPlayerShipList"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmClRequestPlayerVehicleList, SSerializedRemoteMethodParams(CryStringT<char>("ClRequestPlayerShipList"), m_componentID, clientDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestEntityResources, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestEntityResources"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmClRequestEntityResources, SSerializedRemoteMethodParams(CryStringT<char>("ClResponseEntityResources"), m_componentID, clientDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestWarehouseOrder, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestWarehouseOrder"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestRemoveWarehouseOrder, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestRemoveWarehouseOrder"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestRemoveAllWarehouseOrders, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestRemoveAllWarehouseOrders"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestBeginWarehouseOrder, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestBeginWarehouseOrder"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestStopWarehouseOrder, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestStopWarehouseOrder"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestWarehouseInventory, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestWarehouseInventory"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmClResponseWarehouseInventory, SSerializedRemoteMethodParams(CryStringT<char>("ClResponseWarehouseInventory"), m_componentID, clientDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestOpenLoadingPlatform, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestOpenLoadingPlatform"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestCloseLoadingPlatform, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestCloseLoadingPlatform"), m_componentID, serverDirection, localMode));
	pSerializedComponent->RegisterRemoteMethod(m_rmSvRequestSpawnVehicleInLoadingPlatform, SSerializedRemoteMethodParams(CryStringT<char>("SvRequestSpawnVehicleInLoadingPlatform"), m_componentID, serverDirection, localMode));
}

void CEntityComponentCargoDebugHelper::UnregisterFromExternalSystems()
{
	m_vehicleRequest.Cancel();
}

static SCargoAmount ComputePercentOfFreeCapacity(const SCargoAmount& totalCapacity, const SCargoAmount& totalOccupancyEffective, int32 percent)
{
	const int64 freeMicroCargoUnits = totalCapacity.m_microCargoUnits - totalOccupancyEffective.m_microCargoUnits;
	const double scaledMicroCargoUnits = static_cast<double>(static_cast<float>(percent)) * static_cast<double>(freeMicroCargoUnits);
	const SCargoAmount scaledAmount(SMicroCargoUnit(static_cast<int64>(scaledMicroCargoUnits)));
	return SCargoAmount(SMicroCargoUnit(scaledAmount.m_microCargoUnits / 100));
}

static void CreateGridItemsPercent(EntityId vehicleId, const CryGUID& entityClassGUID, int32 percent, CigFunction<void(std::vector<ICargoSystem::SGridItemCreationParams>&&)>&& callback)
{
	gEnv->pCargoSystem->AsyncGetTotalCargoCapacityAndOccupancy(
		vehicleId,
		[entityClassGUID, percent, callback](uint64 capacityAndOccupancyRequestId, ECargoQueryCapacityResult capacityAndOccupancyQueryResult, const SCargoAmount& totalCapacity, const SCargoAmount& totalOccupancyRaw, const SCargoAmount& totalOccupancyEffective, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes, std::vector<SGridCapacityAndOccupancy>&& gridCapacities)
		{
			const SCargoAmount effectiveCapacity = ComputePercentOfFreeCapacity(totalCapacity, totalOccupancyEffective, percent);

			const IEntityClass* pEntityClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(entityClassGUID);
			if (pEntityClass == nullptr)
			{
				return;
			}

			const CIGInplaceTrie<EComponentTypeIndex>::SEntry resourceContainerComponentId = IEntityComponentResourceContainer::GetClassComponentId();
			const std::vector<SComponentParamsPair>& componentParams = pEntityClass->GetClassComponentParams();
			std::vector<SComponentParamsPair>::const_iterator paramsIt = std::find_if(componentParams.begin(), componentParams.end(), [resourceContainerComponentId](const SComponentParamsPair& paramsPair)
			{
				return paramsPair.componentId == resourceContainerComponentId;
			});
			if (paramsIt == componentParams.end())
			{
				return;
			}

			const SResourceContainerParams* pContainerParams = DataCore_DynamicCast<SResourceContainerParams, SDataCoreComponentParams>(paramsIt->params.pRawParams.p);
			if (pContainerParams == nullptr)
			{
				return;
			}

			const SStandardCargoUnit containerCapacity(pContainerParams->capacity->GetStandardCargoUnits());
			const double effectiveStandardCargoUnits = effectiveCapacity.GetStandardCargoUnits();
			const uint32 quantity = static_cast<uint32>(effectiveStandardCargoUnits / containerCapacity.GetFractionalStandardCargoUnits());

			std::vector<ICargoSystem::SGridItemCreationParams> gridItems;
			gridItems.emplace_back(entityClassGUID, CigFunction<void(SEntityCreationParams&, std::shared_ptr<IEntitySnapshot>&)>(), quantity);
			callback(std::move(gridItems));
		});
}

void CEntityComponentCargoDebugHelper::SvRequestAddResources(EntityId vehicleId, EntityId legalOwnerId, int64 amount, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode)
{
	CigFunction<void(const SCargoAmount&)> addResources = [this, vehicleId, legalOwnerId, resourceGuid](const SCargoAmount& resourceAmount)
	{
		std::vector<ICargoSystem::SResourceQuantityEntry> addedResources;
		ICargoSystem::SResourceQuantityEntry resourceEntry;
		resourceEntry.resourceInstance = SResourceWithQuality<CryGUID>(resourceGuid);
		resourceEntry.quantity = resourceAmount;
		addedResources.emplace_back(resourceEntry);
		IEntityPtr pThisEntity = m_pEntityPtr;
		gEnv->pCargoSystem->AsyncAddResourcesToCargoGrids_DGS(vehicleId, legalOwnerId, std::move(addedResources), [pThisEntity](uint64 requestId, ECargoAddResourcesResult result)
		{
			if (pThisEntity && result != ECargoAddResourcesResult::Success && g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
			{
				const char* resultName = SerializedMetaDataEnumLookupFromValue(static_cast<int64>(result), SSerializedMetaData<ECargoAddResourcesResult>::nameMap, 15u);
				CIG_TRACE_INFO(
					{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
					"CEntityComponentCargoDebugHelper::SvRequestAddResources::<lambda_1>::()::<lambda_1>::operator ()",
					"[CargoSystem] Add Resources Request Failed for the reason [$$]",
					resultName);
			}
		});
	};

	if (addMode != ECargoDebugRequestMode::kPercent)
	{
		addResources(SCargoAmount(SMicroCargoUnit(1000000 * amount)));
		return;
	}

	const int32 percent = static_cast<int32>(std::clamp<int64>(amount, 0, 100));
	gEnv->pCargoSystem->AsyncGetTotalCargoCapacityAndOccupancy(
		vehicleId,
		[addResources, percent](uint64 capacityAndOccupancyRequestId, ECargoQueryCapacityResult capacityAndOccupancyQueryResult, const SCargoAmount& totalCapacity, const SCargoAmount& totalOccupancyRaw, const SCargoAmount& totalOccupancyEffective, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes, std::vector<SGridCapacityAndOccupancy>&& gridCapacities)
		{
			addResources(ComputePercentOfFreeCapacity(totalCapacity, totalOccupancyEffective, percent));
		});
}

void CEntityComponentCargoDebugHelper::SvRequestCreateEntities(EntityId vehicleId, EntityId legalOwnerId, std::vector<std::pair<CryGUID, uint32>>&& items, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode)
{
	IEntityPtr pThisEntity = m_pEntityPtr;
	CigFunction<void(std::vector<ICargoSystem::SGridItemCreationParams>&&)> createGridItems = [this, pThisEntity, vehicleId, legalOwnerId, resourceGuid](std::vector<ICargoSystem::SGridItemCreationParams>&& gridItems)
	{
		gEnv->pCargoSystem->AsyncCreateGridItemsToEntity(
			vehicleId,
			legalOwnerId,
			std::move(gridItems),
			[this, pThisEntity, vehicleId](uint64 requestId, EInventoryContainerRequestResult result, std::vector<ICargoSystem::SGridItemCreationParams>&& createdItems, std::vector<std::vector<EntityId>>&& createdGEIDsByItem)
			{
				const char* resultString = "Successfully Created";
				if (result != EInventoryContainerRequestResult::Running)
				{
					resultString = SerializedMetaDataEnumLookupFromValue(static_cast<int64>(result), SSerializedMetaData<EInventoryContainerRequestResult>::nameMap, 2u);
				}

				uint64 createdCount = 0;
				std::vector<EntityId, TempAllocator<EntityId>> createdEntityIds;
				for (const std::vector<EntityId>& itemEntityIds : createdGEIDsByItem)
				{
					for (const EntityId& createdEntityId : itemEntityIds)
					{
						++createdCount;
						createdEntityIds.emplace_back(createdEntityId);
					}
				}

				CIG_TRACE_DEBUG(
					{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
					"CEntityComponentCargoDebugHelper::SvRequestCreateEntities::<lambda_1>::()::<lambda_1>::operator ()",
					"$$ $$ containers to [vehicle:$$]",
					STraceScope::GetTraceId(),
					cigTraceFld_Line(394),
					cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
					cigTraceFld_Function("CEntityComponentCargoDebugHelper::SvRequestCreateEntities::<lambda_1>::()::<lambda_1>::operator ()"),
					createdCount,
					resultString,
					vehicleId);
			});
	};

	if (addMode == ECargoDebugRequestMode::kAmount)
	{
		std::vector<ICargoSystem::SGridItemCreationParams> gridItems;
		gridItems.reserve(items.size());
		for (const std::pair<CryGUID, uint32>& item : items)
		{
			gridItems.emplace_back(item.first, CigFunction<void(SEntityCreationParams&, std::shared_ptr<IEntitySnapshot>&)>(), item.second);
		}
		createGridItems(std::move(gridItems));
		return;
	}

	if (addMode != ECargoDebugRequestMode::kPercent || items.empty())
	{
		return;
	}

	const std::pair<CryGUID, uint32>& firstItem = items.front();
	const int32 percent = static_cast<int32>(std::min<uint32>(firstItem.second, 100u));
	CreateGridItemsPercent(vehicleId, firstItem.first, percent, std::move(createGridItems));
}

void CEntityComponentCargoDebugHelper::SvRequestRemoveResources(EntityId vehicleId, EntityId playerId, int64 amount, const CryGUID& resourceGUID, ECargoDebugRequestMode removeMode)
{
	CigFunction<void(const SCargoAmount&)> removeResources = [this, vehicleId, resourceGUID, playerId](const SCargoAmount& resourceAmount)
	{
		std::vector<ICargoSystem::SSellingResourceQuantityEntry> removedResources;
		ICargoSystem::SSellingResourceQuantityEntry resourceEntry;
		resourceEntry.resourceClassGUID = resourceGUID;
		resourceEntry.legalOwnerId = playerId;
		resourceEntry.quantity = resourceAmount;
		removedResources.emplace_back(resourceEntry);
		eastl::vector<EntityId> ownerIdSellingFrom;
		IEntityPtr pThisEntity = m_pEntityPtr;
		gEnv->pCargoSystem->AsyncRemoveResourcesFromCargoGrids_DGS(vehicleId, std::move(removedResources), SInventoryId::INVALID, std::move(ownerIdSellingFrom), [pThisEntity](uint64 requestId, ECargoRemoveResourcesResult result)
		{
			if (pThisEntity && result != ECargoRemoveResourcesResult::Success && g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
			{
				const char* resultName = SerializedMetaDataEnumLookupFromValue(static_cast<int64>(result), SSerializedMetaData<ECargoRemoveResourcesResult>::nameMap, 15u);
				CIG_TRACE_INFO(
					{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
					"CEntityComponentCargoDebugHelper::SvRequestRemoveResources::<lambda_1>::()::<lambda_1>::operator ()",
					"[CargoSystem] Remove Resources Request Failed for the reason [$$]",
					resultName);
			}
		});
	};

	if (removeMode != ECargoDebugRequestMode::kPercent)
	{
		removeResources(SCargoAmount(SMicroCargoUnit(1000000 * amount)));
		return;
	}

	const int32 percent = static_cast<int32>(std::clamp<int64>(amount, 0, 100));
	gEnv->pCargoSystem->AsyncGetTotalCargoCapacityAndOccupancy(
		vehicleId,
		[removeResources, percent](uint64 capacityAndOccupancyRequestId, ECargoQueryCapacityResult capacityAndOccupancyQueryResult, const SCargoAmount& totalCapacity, const SCargoAmount& totalOccupancyRaw, const SCargoAmount& totalOccupancyEffective, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes, std::vector<SGridCapacityAndOccupancy>&& gridCapacities)
		{
			const SCargoAmount occupiedAmount(SMicroCargoUnit(totalOccupancyEffective.m_microCargoUnits * percent / 100));
			removeResources(occupiedAmount);
		});
}

void CEntityComponentCargoDebugHelper::SvRequestDestroyEntities(EntityId vehicleId, std::vector<std::pair<CryGUID, uint32>>&& items, ECargoDebugRequestMode removeMode)
{
	CigFunction<bool(const SInventoryContainerGridItem&)> removeAllFn = [](const SInventoryContainerGridItem& gridItem)
	{
		return true;
	};

	CigFunction<bool(const SInventoryContainerGridItem&)> removeAmountFn = [remainingItems = std::move(items)](const SInventoryContainerGridItem& gridItem) mutable
	{
		for (std::pair<CryGUID, uint32>& remainingItem : remainingItems)
		{
			if (remainingItem.first != gridItem.classGUID || remainingItem.second == 0)
			{
				continue;
			}
			--remainingItem.second;
			return true;
		}
		return false;
	};

	CigFunction<bool(const SInventoryContainerGridItem&)> whichPred;
	if (removeMode == ECargoDebugRequestMode::kAll)
	{
		whichPred = std::move(removeAllFn);
	}
	else if (removeMode == ECargoDebugRequestMode::kAmount)
	{
		whichPred = std::move(removeAmountFn);
	}

	gEnv->pCargoSystem->AsyncDestroyGridItemsFromEntity(vehicleId, std::move(whichPred), [vehicleId](uint64 requestId, EInventoryContainerRequestResult result)
	{
		const CryStackStringT<char, 512> resultStr(result == EInventoryContainerRequestResult::Running ? "Successfully destroyed" : "Failed to destroy");
		CIG_TRACE_DEBUG(
			{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
			"CEntityComponentCargoDebugHelper::SvRequestDestroyEntities::<lambda_3>::operator ()",
			"$$ containers from [vehicle:$$]",
			resultStr.c_str(),
			vehicleId);
	});
}

void CEntityComponentCargoDebugHelper::SvRequestModifyEntities(EntityId vehicleId, VectorMap<EntityId, std::vector<std::pair<CryGUID, int64>>>&& entityResources)
{
	SResourceContainerModifyMapValuesRequest request;
	request.pRequestingComponent = GetComponentPtr();
	request.context = "CEntityComponentCargoDebugHelper::SvRequestModifyEntities";
	request.action = static_cast<EResourceContainerAction>(3);

	for (const std::pair<EntityId, std::vector<std::pair<CryGUID, int64>>>& entityEntry : entityResources)
	{
		for (const std::pair<CryGUID, int64>& resourceEntry : entityEntry.second)
		{
			const SInventoryId vehicleInventoryId = SInventoryId::Container(vehicleId);
			AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, VectorMap<SResourceWithQuality<CryGUID>, int64>>& entityValueMap = request.values[vehicleInventoryId][entityEntry.first];
			entityValueMap.Set(SResourceWithQuality<CryGUID>(resourceEntry.first), resourceEntry.second);
		}
	}

	IEntityComponentResourceContainer::AsyncModifyValueMaps(std::move(request));
}

void CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList(bool bForce)
{
	if (bForce)
	{
		m_vehicleRequest.Cancel();
	}

	if (m_vehicleRequest.IsValid() && !m_vehicleRequest.IsFinished())
	{
		return;
	}

	if (gEnv->bOnline)
	{
		const EntityId playerId = GetEntityId();
		IEntityPtr pThis = m_pEntityPtr;
		IStowContextAPI* pStowContextAPI = gEnv->pCIGServices->GetExternal()->GetStowContextAPI();
		CFuture<CigResult<std::vector<SStowContext>, CigError>> vehicleQuery = pStowContextAPI->QueryVehiclesByOwner(playerId, PROFILE_GAME_CARGO);
		m_vehicleRequest = vehicleQuery.OnResolved([this, playerId, pThis](CigResult<std::vector<SStowContext>, CigError>&& result)
		{
			if (!pThis)
			{
				return;
			}

			if (!result)
			{
				IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
				const char* playerName = pPlayer ? pPlayer->GetName() : "(unspawned)";
				CIG_TRACE_ERROR(
					{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
					"CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList::<lambda_2>::operator ()",
					"Vehicle legal query was unsuccessful. Failed for the playerId: [$$] for the player named: [$$] with Error: $$",
					STraceScope::GetTraceId(),
					cigTraceFld_Line(606),
					cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
					cigTraceFld_Function("CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList::<lambda_2>::operator ()"),
					playerId,
					playerName,
					result.GetError());
				return;
			}

			const std::vector<SStowContext>& stowContexts = result.GetValue();
			if (stowContexts.empty())
			{
				IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
				const char* playerName = pPlayer ? pPlayer->GetName() : "(unspawned)";
				CIG_TRACE_DEBUG(
					{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
					"CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList::<lambda_2>::operator ()",
					"Vehicle legal query found no vehicles! for the playerId: [$$] for the player named: [$$]",
					STraceScope::GetTraceId(),
					cigTraceFld_Line(617),
					cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
					cigTraceFld_Function("CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList::<lambda_2>::operator ()"),
					playerId,
					playerName);
				return;
			}

			std::vector<SStowContext> shipData;
			for (const SStowContext& stowContext : stowContexts)
			{
				const IEntityClass* pClass = stowContext.pClass;
				if (pClass == nullptr)
				{
					IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
					const char* playerName = pPlayer ? pPlayer->GetName() : "(unspawned)";
					CIG_TRACE_ERROR(
						{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
						"CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList::<lambda_2>::operator ()",
						"Vehicle legal query was given a null entity class!? Failed for entityId [$$] Failed for the playerId: [$$] for the player named: [$$]",
						STraceScope::GetTraceId(),
						cigTraceFld_Line(634),
						cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
						cigTraceFld_Function("CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList::<lambda_2>::operator ()"),
						stowContext.entityId,
						playerId,
						playerName);
					continue;
				}

				EItemType itemType = static_cast<EItemType>(193);
				const SAttachableComponentParams* pAttachableParams = pClass->GetComponentParams<SAttachableComponentParams>(IAttachableComponent::GetClassComponentId());
				if (pAttachableParams != nullptr)
				{
					itemType = pAttachableParams->AttachDef.Type;
					if (itemType == EItemType::NOITEM_Vehicle)
					{
						shipData.push_back(stowContext);
						continue;
					}
				}

				IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
				const char* playerName = pPlayer ? pPlayer->GetName() : "(unspawned)";
				const char* itemTypeName = SItemType::FromEnum(itemType, "UNDEFINED");
				const char* className = pClass->GetName();
				CIG_TRACE_ERROR(
					{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
					"CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList::<lambda_2>::operator ()",
					"Vehicle legal query was given a class that is not a vehicle!? Failed For entityId [$$], of the entityClass [$$], with the ItemType: [$$] Failed for the playerId: [$$] for the player named: [$$]",
					STraceScope::GetTraceId(),
					cigTraceFld_Line(655),
					cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
					cigTraceFld_Function("CEntityComponentCargoDebugHelper::SvRequestPlayerVehicleList::<lambda_2>::operator ()"),
					stowContext.entityId,
					className,
					itemTypeName,
					playerId,
					playerName);
			}

			OnVehicleQueryResponse(std::move(shipData));
		});
		return;
	}

	IEntityPtr pPlayerEntity = m_pEntityPtr;
	const SSolarSystemZoneHandle hSolarSystemZone = pPlayerEntity->GetSolarSystemZone();
	SZoneQuery zoneQuery(static_cast<SZoneObject::EType>(30770), hSolarSystemZone, PROFILE_GAME_CARGO, "Zone Vehicle Query");
	std::vector<SStowContext> shipData;
	gEnv->pEntitySystem->QueryEntities(zoneQuery, [&shipData](const SZoneQueryObjectResult& zoneResult)
	{
		IEntity* pEntity = zoneResult.pEntity;
		if (pEntity == nullptr)
		{
			return;
		}

		TComponentPtr<IVehicle> pVehicle = pEntity->GetComponent<IVehicle>();
		if (!pVehicle)
		{
			return;
		}

		SStowContext vehicleContext;
		vehicleContext.entityId = pVehicle->GetEntityId();
		vehicleContext.pClass = pEntity->GetClass();
		vehicleContext.ownerId = EntityId();
		vehicleContext.isStowed = false;
		vehicleContext.shardId = gEnv->GetShardId();
		shipData.push_back(vehicleContext);
	}, false);

	std::vector<SDebugVehicleExtraData> extraData(shipData.size());
	m_rmClRequestPlayerVehicleList(EInventoryContainerRequestResult::Running, std::move(shipData), extraData);
}

void CEntityComponentCargoDebugHelper::OnVehicleQueryResponse(std::vector<SStowContext>&& vehicleData)
{
	std::sort(vehicleData.begin(), vehicleData.end(), [](const SStowContext& left, const SStowContext& right)
	{
		return left.entityId < right.entityId;
	});

	std::vector<IEntityDocumentService::SDocumentQuery, TempAllocator<IEntityDocumentService::SDocumentQuery>> queries;
	queries.reserve(vehicleData.size());
	for (const SStowContext& vehicleContext : vehicleData)
	{
		IEntityDocumentService::SDocumentQuery queryShipState;
		queryShipState.entityId = vehicleContext.entityId;
		queryShipState.documentClass = EEntityDocumentClass::vehicle_state;
		queries.push_back(queryShipState);
	}

	IEntityPtr pThis = m_pEntityPtr;
	IEntityDocumentService* pDocumentService = gEnv->pCIGServices->GetExternal()->GetEntityDocumentService();
	CFuture<CigResult<std::vector<std::shared_ptr<IEntityDocument>>, CigError>> documentQuery = pDocumentService->GetDocument(queries, PROFILE_ENTITY_DOCUMENTS);
	documentQuery.OnResolved([this, pThis, vehicleData = std::move(vehicleData)](CigResult<std::vector<std::shared_ptr<IEntityDocument>>, CigError>&& result) mutable
	{
		if (!pThis)
		{
			return;
		}

		m_requestInProgress = false;

		if (!result)
		{
			CRY_ASSERT(vehicleData.empty() == false);
			CIG_TRACE_ERROR(
				{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Gamecode },
				"GetDocument Vehicle State Failed",
				"Failed to query the state of the vehicles from EDS. Error: $$",
				STraceScope::GetTraceId(),
				cigTraceFld_Line(703),
				cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
				cigTraceFld_Function("CEntityComponentCargoDebugHelper::OnVehicleQueryResponse::<lambda_2>::operator ()"),
				result.GetError());
			m_rmClRequestPlayerVehicleList(EInventoryContainerRequestResult::Failure, std::move(vehicleData), std::vector<SDebugVehicleExtraData>());
			return;
		}

		std::vector<std::shared_ptr<IEntityDocument>> documents = std::move(result.GetValue());
		std::vector<EntityId> destroyedShipList;
		for (const std::shared_ptr<IEntityDocument>& pDocument : documents)
		{
			if (pDocument->documentClass != EEntityDocumentClass::vehicle_state)
			{
				continue;
			}

			const CEntityDocumentVehicleState* pVehicleState = static_cast<const CEntityDocumentVehicleState*>(pDocument.get());
			if (!pVehicleState->isDestroyed)
			{
				continue;
			}
			destroyedShipList.push_back(pDocument->entityId);
		}

		std::vector<SDebugVehicleExtraData> extraData;
		extraData.reserve(vehicleData.size());
		for (const SStowContext& vehicleContext : vehicleData)
		{
			SDebugVehicleExtraData vehicleExtraData;
			vehicleExtraData.isDestroyed = std::find(destroyedShipList.begin(), destroyedShipList.end(), vehicleContext.entityId) != destroyedShipList.end();
			vehicleExtraData.isStored = false;
			extraData.push_back(vehicleExtraData);
		}

		m_rmClRequestPlayerVehicleList(EInventoryContainerRequestResult::Running, std::move(vehicleData), extraData);
	});
}

void CEntityComponentCargoDebugHelper::ClResponsePlayerVehicleList(EInventoryContainerRequestResult result, std::vector<SStowContext>&& data, std::vector<SDebugVehicleExtraData>&& extraData)
{
	gEnv->pCargoSystem->Debug_SetPlayerVehicleListInfo(result, std::move(data), std::move(extraData));
}

void CEntityComponentCargoDebugHelper::SvRequestEntityResources(EntityId vehicle, std::vector<std::pair<CryGUID, EntityId>> entities)
{
	IEntityPtr pVehicle = gEnv->pEntitySystem->GetEntityPtr(vehicle);
	if (pVehicle)
	{
		TEntityResourceMap values;
		for (const std::pair<CryGUID, EntityId>& entityEntry : entities)
		{
			IEntity* pEntity = gEnv->pEntitySystem->GetEntity(entityEntry.second);
			if (pEntity == nullptr)
			{
				continue;
			}

			TComponentPtr<IEntityComponentResourceContainer> pResource = pEntity->GetComponent<IEntityComponentResourceContainer>();
			if (!pResource)
			{
				continue;
			}

			const EntityId resourceEntityId = entityEntry.second;
			pResource->ReadSerializedResourceMap([&values, resourceEntityId](const AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, VectorMap<SResourceWithQuality<CryGUID>, int64>>& resourceMap)
			{
				values[resourceEntityId] = resourceMap;
			});
		}

		m_rmClRequestEntityResources(values);
		return;
	}

	std::map<CryGUID, std::vector<EntityId>, std::less<CryGUID>, TempAllocator<std::pair<const CryGUID, std::vector<EntityId>>>> request;
	for (const std::pair<CryGUID, EntityId>& entityEntry : entities)
	{
		request[entityEntry.first].push_back(entityEntry.second);
	}
	IEntityComponentResourceContainer::AsyncGetResourceValueMaps(SInventoryId::Container(vehicle), request, GetComponentPtr());
}

void CEntityComponentCargoDebugHelper::HandleComponentEvent(const SCEvt_Warehouse_Order_Begin& evt)
{
	CIG_TRACE_INFO(
		{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
		"CEntityComponentCargoDebugHelper::HandleComponentEvent",
		"Warehouse Event [$$]",
		STraceScope::GetTraceId(),
		cigTraceFld_Line(806),
		cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
		cigTraceFld_Function("CEntityComponentCargoDebugHelper::HandleComponentEvent"),
		"SCEvt_Warehouse_Order_Begin");
}

void CEntityComponentCargoDebugHelper::HandleComponentEvent(const SCEvt_Warehouse_Order_Stop& evt)
{
	CIG_TRACE_INFO(
		{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
		"CEntityComponentCargoDebugHelper::HandleComponentEvent",
		"Warehouse Event [$$]",
		STraceScope::GetTraceId(),
		cigTraceFld_Line(812),
		cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
		cigTraceFld_Function("CEntityComponentCargoDebugHelper::HandleComponentEvent"),
		"SCEvt_Warehouse_Order_Stop");

	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	warehouseManager.UnregisterListener(GetEntityId(), GetComponentPtr());
}

void CEntityComponentCargoDebugHelper::HandleComponentEvent(const SCEvt_Warehouse_Order_Finished& evt)
{
	CIG_TRACE_INFO(
		{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Cargo },
		"CEntityComponentCargoDebugHelper::HandleComponentEvent",
		"Warehouse Event [$$]",
		STraceScope::GetTraceId(),
		cigTraceFld_Line(819),
		cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
		cigTraceFld_Function("CEntityComponentCargoDebugHelper::HandleComponentEvent"),
		"SCEvt_Warehouse_Order_Finished");

	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	warehouseManager.UnregisterListener(GetEntityId(), GetComponentPtr());
}

void CEntityComponentCargoDebugHelper::ClResponseEntityResources(TEntityResourceMap entityResources)
{
	gEnv->pCargoSystem->Debug_SetEntityResources(std::move(entityResources));
}

void CEntityComponentCargoDebugHelper::SvRequestWarehouseOrder(SWarehouseOrder&& order, EWarehouseDebugAddMode addMode)
{
	if (order.locationId == 0)
	{
		ISolarSystem* pSolarSystem = gEnv->pGame->GetIGameFramework()->GetISolarSystem();
		order.locationId = pSolarSystem->GetCurrentLocation(m_pEntityPtr);
	}

	if (order.debugRatePerSCU < 0.0f)
	{
		IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
		if (order.type == EWarehouseOrderType::Buy)
		{
			order.debugRatePerSCU = warehouseManager.GetCargoBoxLoadRateInSeconds(order.entityGuid);
		}
		else if (order.type == EWarehouseOrderType::Sell)
		{
			order.debugRatePerSCU = warehouseManager.GetCargoBoxUnloadRateInSeconds(order.entityGuid);
		}
	}

	if (addMode == EWarehouseDebugAddMode::kAmount)
	{
		IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
		warehouseManager.AddOrder(std::move(order), [](EWarehouseOrderResult result, uint64 requestId)
		{
		});
		return;
	}

	if (addMode != EWarehouseDebugAddMode::kPercent)
	{
		return;
	}

	order.entityCount = std::clamp(order.entityCount, 0, 100);
	const SWarehouseOrder percentOrder(order);
	gEnv->pCargoSystem->AsyncGetTotalCargoCapacityAndOccupancy(
		order.vehicleId,
		[percentOrder](uint64 capacityAndOccupancyRequestId, ECargoQueryCapacityResult capacityAndOccupancyQueryResult, const SCargoAmount& totalCapacity, const SCargoAmount& totalOccupancyRaw, const SCargoAmount& totalOccupancyEffective, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes, std::vector<SGridCapacityAndOccupancy>&& gridCapacities)
		{
			const SCargoAmount effectiveCapacity = ComputePercentOfFreeCapacity(totalCapacity, totalOccupancyEffective, percentOrder.entityCount);
			const IEntityClass* pEntityClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(percentOrder.entityGuid);
			if (pEntityClass == nullptr)
			{
				return;
			}

			const SResourceContainerParams* pContainerParams = pEntityClass->GetComponentParams<SResourceContainerParams>(IEntityComponentResourceContainer::GetClassComponentId());
			if (pContainerParams == nullptr)
			{
				return;
			}

			const SStandardCargoUnit containerCapacity(pContainerParams->capacity->GetStandardCargoUnits());
			SWarehouseOrder resolvedOrder(percentOrder);
			resolvedOrder.entityCount = static_cast<int32>(effectiveCapacity.GetStandardCargoUnits() / containerCapacity.GetFractionalStandardCargoUnits());
			IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
			warehouseManager.AddOrder(std::move(resolvedOrder), [](EWarehouseOrderResult result, uint64 requestId)
			{
			});
		});
}

void CEntityComponentCargoDebugHelper::SvRequestRemoveWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType type)
{
	SWarehouseOrderQuery query;
	query.entityGuid = resourceGuid;
	query.playerId = GetEntityId();
	query.type = type;
	query.locationId = locationId;
	query.vehicleId = vehicleId;
	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	warehouseManager.Debug_CancelSingleOrder(query);
}

void CEntityComponentCargoDebugHelper::SvRequestRemoveAllWarehouseOrders()
{
	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	warehouseManager.CancelAllOrdersForPlayer(GetEntityId());
}

void CEntityComponentCargoDebugHelper::SvRequestBeginWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType type)
{
	SWarehouseStatusQuery query;
	query.playerId = GetEntityId();
	query.locationId = locationId;
	query.vehicleId = vehicleId;

	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	warehouseManager.BeginOrder(query, [](EWarehouseOrderResult result, uint64 requestId)
	{
	});

	warehouseManager.RegisterListener(GetEntityId(), GetComponentPtr());
}

void CEntityComponentCargoDebugHelper::SvRequestStopWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType type)
{
	SWarehouseStatusQuery query;
	query.playerId = GetEntityId();
	query.locationId = locationId;
	query.vehicleId = vehicleId;
	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	warehouseManager.StopOrderStatus(query);
}

void CEntityComponentCargoDebugHelper::SvRequestWarehouseInventory()
{
	IEntityPtr pThis = m_pEntityPtr;
	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	const EntityId playerId = GetEntityId();
	std::vector<EntityId> playerIds{ GetEntityId() };
	warehouseManager.AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, pThis, playerId](EWarehouseOrderResult result, uint64 requestId, std::map<EntityId, TWarehouseInventory>&& playerOrders)
		{
			if (!pThis)
			{
				return;
			}

			std::map<EntityId, TWarehouseInventory>::iterator playerOrdersIt = playerOrders.find(playerId);
			if (playerOrdersIt == playerOrders.end())
			{
				m_rmClResponseWarehouseInventory(TWarehouseInventory());
				return;
			}
			m_rmClResponseWarehouseInventory(std::move(playerOrdersIt->second));
		});
}

void CEntityComponentCargoDebugHelper::ClResponseWarehouseInventory(TWarehouseInventory orders)
{
	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	warehouseManager.Debug_SetWarehouseInventory(std::move(orders));
}

void CEntityComponentCargoDebugHelper::SvRequestOpenLoadingPlatform(EntityId loadingPlatformId)
{
	IEntityPtr pPlatformEntity = gEnv->pEntitySystem->GetEntityPtr(loadingPlatformId);
	if (!pPlatformEntity)
	{
		return;
	}

	SCEvtNotify_OnPlatformStateRequestOpen openRequest;
	gEnv->pEntitySystem->QueueEventToEntity(pPlatformEntity, openRequest);
}

void CEntityComponentCargoDebugHelper::SvRequestCloseLoadingPlatform(EntityId loadingPlatformId)
{
	IEntityPtr pPlatformEntity = gEnv->pEntitySystem->GetEntityPtr(loadingPlatformId);
	if (!pPlatformEntity)
	{
		return;
	}

	SCEvtNotify_OnPlatformStateRequestClose closeRequest;
	gEnv->pEntitySystem->QueueEventToEntity(pPlatformEntity, closeRequest);
}

void CEntityComponentCargoDebugHelper::SvRequestSpawnVehicleInLoadingPlatform(EntityId manager, CryStringT<char> vehicleSpawnName, EntityId landingArea, EntityId actorEntity)
{
	IEntityPtr pLandingAreaEntity = gEnv->pEntitySystem->GetEntityPtr(landingArea);
	if (!pLandingAreaEntity)
	{
		CIG_TRACE_ERROR(
			{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Gamecode },
			"CEntityComponentCargoDebugHelper::SvRequestSpawnVehicleInLoadingPlatform -",
			"Landing Area could not be found.",
			STraceScope::GetTraceId(),
			cigTraceFld_Line(967),
			cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
			cigTraceFld_Function("CEntityComponentCargoDebugHelper::SvRequestSpawnVehicleInLoadingPlatform"));
		return;
	}

	TComponentPtr<ILandingArea> pLandingArea = pLandingAreaEntity->GetComponent<ILandingArea>();
	if (!pLandingArea)
	{
		CIG_TRACE_ERROR(
			{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Gamecode },
			"CEntityComponentCargoDebugHelper::SvRequestSpawnVehicleInLoadingPlatform -",
			"Landing Area entity does not have a landing area component",
			STraceScope::GetTraceId(),
			cigTraceFld_Line(977),
			cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
			cigTraceFld_Function("CEntityComponentCargoDebugHelper::SvRequestSpawnVehicleInLoadingPlatform"));
		return;
	}

	const EntityId reservingVehicleId = pLandingArea->GetReservingVehicleId();
	IEntityPtr pReservingVehicle = gEnv->pEntitySystem->GetEntityPtr(reservingVehicleId);
	if (pReservingVehicle)
	{
		return;
	}

	const IEntityClass* pVehicleClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(vehicleSpawnName.c_str());
	if (pVehicleClass == nullptr)
	{
		return;
	}

	SEntityCreationParams ecparams;
	ecparams.AddFlags(ENTITY_FLAG_REPLICATION_ROOT);
	ecparams.SetClass(pVehicleClass);

	QuatT_tpl<double> spawnLocation(IDENTITY);
	const EntityId zoneHostId = pLandingAreaEntity->GetZoneHostId();
	pLandingArea->ApplySpawnOffset(pVehicleClass, spawnLocation, spawnLocation.t, spawnLocation.q);
	ecparams.SetZoneTransform(spawnLocation, zoneHostId);
	ecparams.zoneHostId_Deprecated = zoneHostId;
	ecparams.AttachToParentEntity(landingArea, spawnLocation, static_cast<SEntitySpawnParams::EParentAttachType>(0));

	std::shared_ptr<IEntitySnapshot> pSnapshot = gEnv->pEntitySystem->CreateSnapshot();
	pSnapshot->Set("vc.spawnLandingArea", eSVF_None, landingArea);
	pSnapshot->Set("vc.trackedByPlayer", eSVF_None, actorEntity);
	const SCItemControllableManager::ESpawnFlags spawnFlags = SCItemControllableManager::ESpawnFlags::DeployLandingGears;
	pSnapshot->Set("cm.spawnFlags", eSVF_None, spawnFlags);
	const bool physicsSpawnCheckOff = true;
	pSnapshot->Set("vc.physSpawnCheckOff", eSVF_None, physicsSpawnCheckOff);

	std::unique_ptr<IEntityCreationBatch> pBatch = gEnv->pEntitySystem->CreateEntityCreationBatch("SpawnShip", DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO));
	pBatch->SetCompletionCallback([manager, vehicleSpawnName](const IEntityCreationBatch& batch, const CigError& error)
	{
		if (!error.ok())
		{
			const std::string errorMessage = error.error_message();
			CIG_TRACE_ERROR(
				{ DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), ETraceTag::Gamecode },
				"CEntityComponentCargoDebugHelper::SvRequestSpawnVehicleInLoadingPlatform - ",
				"Failed to spawn %s with eror %s",
				STraceScope::GetTraceId(),
				cigTraceFld_Line(1012),
				cigTraceFld_Filename("C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core/EntityComponentCargoDebugHelper.cpp"),
				cigTraceFld_Function("CEntityComponentCargoDebugHelper::SvRequestSpawnVehicleInLoadingPlatform::<lambda_1>::operator ()"),
				vehicleSpawnName,
				errorMessage);
			return;
		}

		IEntityPtr pManagerEntity = gEnv->pEntitySystem->GetEntityPtr(manager);
		SCEvtNotify_OnPlatformStateRequestOpen openRequest;
		gEnv->pEntitySystem->QueueEventToEntity(pManagerEntity, openRequest);
	});

	EntityId vehicleId;
	pBatch->AddEntity(vehicleId, ecparams, pSnapshot);
	const CTimeValue reservationTime = gEnv->pTimer->GetFrameStartTime(ITimer::ETIMER_GAME);
	pLandingArea->SetReservingData(actorEntity, vehicleId, reservationTime, false);
	gEnv->pEntitySystem->SubmitEntityCreationBatch(std::move(pBatch));
}
