#include "pch.h"
#include "Core/CargoSystem.h"

#include "Core/CargoPacking.h"
#include "Core/EntityComponentCargoDebugHelper.h"
#include "Core/EntityComponentCargoInterface.h"
#include "Core/EntityComponentResourceContainer.h"
#include "Core/WarehouseManager.h"
#include <CigServices/ICigServices.h>
#include <CigServices/IInventoryApi.h>
#include <ContainerPacking/ContainerPacking.h>
#include <CryCore/Containers/CigTmpMap.h>
#include <CryCore/Containers/CigTmpVector.h>
#include <CryCore/Profiling/CigProfile.h>
#include <CryCore/Tracing/CigTrace.h>
#include <CryDataCore/DataCoreRecordRef.h>
#include <CryDataCore/IDataCore.h>
#include <CryDevTools/IDevelopmentTools.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CryGame/IGame.h>
#include <CryGame/IGameFramework.h>
#include <CryJobs/IJobManager.h>
#include <CryRenderer/IRenderer.h>
#include <CryZoneSystem/IZoneSystem.h>
#include <DebugGuiUsers/UserDefCargoSystem.h>
#include <EntityGraph/EntityGraphQueryUtil.h>
#include <ICIGCargoSystem/CargoSystemUtilities.h>
#include <ICIGCargoSystem/Defs/CargoSystem_def.inl>
#include <ICIGCargoSystem/Defs/ResourceTypeDatabase_def.inl>
#include <ICIGCargoSystem/ICIGCargoSystemCVars.h>
#include <ICIGCargoSystem/ResourceContainerUtilities.h>
#include <IGameDll/IInventoryContainerComponent.h>
#include <IGameDll/IVehicle.h>
#include <IGameDll/InventoryUtils.h>
#include <algorithm>

std::vector<SDebugPlayerVehicleInfo> CCargoSystem::ms_debugPlayerVehicleListInfo;
bool CCargoSystem::ms_bDebugRefresingList = false;
bool CCargoSystem::ms_bDebugRefreshingResources = false;
CCargoSystem::TEntityResourceMaps CCargoSystem::ms_debugEntityResources;
CFreeFormVariable<SResourceCrcState> g_resourceContainerFreeFormMap("rccntr.valueMap", SResourceCrcState());

DC_DECLARE_AUTO_REGISTER(CCargoSystem)
{
	DC_REGISTER_STRUCT("BaseDensityUnit", SBaseDensityUnit);
	DC_REGISTER_STRUCT("GramsPerCubicCentimeter", SGramsPerCubicCentimeterData);
	DC_REGISTER_STRUCT("KilogramsPerCubicMeter", SKilogramsPerCubicMeterData);
	DC_REGISTER_STRUCT("ResourceTypeDensity", SResourceTypeDensity);
	DC_REGISTER_STRUCT("ResourceTypeDensityType", SResourceTypeDensityType);
	DC_REGISTER_STRUCT("ResourceTypeMolarMass", SResourceTypeMolarMass);
	DC_REGISTER_STRUCT_EX("ResourceTypeDatabase", SResourceTypeDatabase, true);
	RegisterDataCoreStructure<SResourceTypeGroup>(false);
	DC_REGISTER_STRUCT("ResourceType", SResourceType);
	DC_REGISTER_STRUCT("ResourceTypeProperties", SResourceTypeProperties);
	DC_REGISTER_STRUCT("ResourceTypeVolatility", SResourceTypeVolatility);
	DC_REGISTER_STRUCT("SResourceTypeDefaultCargoContainers", SResourceTypeDefaultCargoContainers);
	DC_REGISTER_STRUCT("ResourceContainerDefaultCompositionEntry", SResourceContainerDefaultCompositionEntry);
	DC_REGISTER_ENUM("EResourceContainerMutabilityLevel", SResourceContainerMutabilityLevel);
	CEntityComponentResourceContainer::RegisterCVars();
	DC_REGISTER_ENUM("CargoFaceStackingSupport", SCargoFaceStackingSupport);
	DC_REGISTER_STRUCT("CargoGridOccupantFace", SCargoGridOccupantFace);
	RegisterDataCoreStructure<SCargoGridOccupantProperties>(false);
}

void CCargoSystem::DataCore_PostInitialize()
{
	m_warehouseManager.DataCore_PostInitialize();
	RegisterResources();
	ValidateDefaultCargoContainers();
}

void CCargoSystem::CompleteInit()
{
	SBackgroundJob backgroundJob;
	backgroundJob.sJobName = "CCargoSystem::CompleteInit";
	backgroundJob.eSubSystem = PROFILE_GAME_COMPONENTS;
	backgroundJob.ePriority = 1;
	backgroundJob.bRunAsBackgroundJob = true;
	backgroundJob.pFunctor = [this]()
	{
		RegisterVehicleDefaultCargo();
	};
	gEnv->pJobManager->SubmitBackgroundWork(backgroundJob);
}

void CCargoSystem::Initialize()
{
	IDevelopmentTools* pDevTools = gEnv->pDevTools;
	if (pDevTools == nullptr)
	{
		return;
	}

	DebugGuiUser::ICargoSystemUI* pCargoSystemUI = static_cast<DebugGuiUser::ICargoSystemUI*>(pDevTools->GetDebugGuiUser(CargoSystem));
	if (pCargoSystemUI != nullptr)
	{
		pCargoSystemUI->Register();
	}
}

void CCargoSystem::Update()
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	if (g_pCargoSystemCVars->g_cargo.testPackingOnBoot == 1)
	{
		m_packingUnitTestDriver.Update();
	}

	const int currentFrameId = gEnv->pRenderer->GetFrameID();
	m_callbackQueue.ExecuteCallbacks([currentFrameId](const int& queuedFrameId)
	{
		const bool bIsDeferred = currentFrameId < queuedFrameId;
		return bIsDeferred ? EDeferredCallbackTest::Defer : EDeferredCallbackTest::Execute;
	});

	m_warehouseManager.Update();
	DebugGuiUpdate();
}

void CCargoSystem::DebugGuiUpdate()
{
	IDevelopmentTools* pDevTools = gEnv->pDevTools;
	if (pDevTools == nullptr)
	{
		return;
	}

	DebugGuiUser::ICargoSystemUI* pCargoSystemUI = static_cast<DebugGuiUser::ICargoSystemUI*>(pDevTools->GetDebugGuiUser(CargoSystem));
	if (pCargoSystemUI != nullptr)
	{
		pCargoSystemUI->Update();
	}
}

const SCargoDebugCVars& CCargoSystem::GetCVars() const
{
	return *g_pCargoSystemCVars;
}

CFreeFormVariable<SResourceCrcState>& CCargoSystem::GetFreeFormValueMap()
{
	return g_resourceContainerFreeFormMap;
}

IWarehouseManager& CCargoSystem::GetWarehouseManager()
{
	return m_warehouseManager;
}

const IContainerPacking& CCargoSystem::GetContainerPacking() const
{
	return m_containerPacking;
}

bool CCargoSystem::RegisterShipDefaultCargoCapacity(const IEntityClass* pEntityClass)
{
	if (pEntityClass == nullptr)
	{
		return false;
	}

	if (!pEntityClass->ContainsComponent(IVehicle::GetClassComponentId()))
	{
		return false;
	}

	const SEntityComponentDefaultLoadoutParams* pDefaultLoadoutParams = pEntityClass->GetComponentParams<SEntityComponentDefaultLoadoutParams>(IEntityComponentDefaultLoadout::GetClassComponentId());
	if (pDefaultLoadoutParams == nullptr)
	{
		return false;
	}

	const SItemPortLoadoutParams* pLoadout = pDefaultLoadoutParams->GetLoadout();
	if (pLoadout == nullptr)
	{
		return false;
	}

	std::vector<SItemPortItemParams, TempAllocator<SItemPortItemParams>> pendingItems(pLoadout->items.begin(), pLoadout->items.end());
	SCargoAmount totalCargoAmount;

	while (!pendingItems.empty())
	{
		const SItemPortItemParams itemParams = pendingItems.back();
		pendingItems.pop_back();

		IEntityClass* pItemClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(itemParams.itemClass.c_str());
		if (pItemClass == nullptr)
		{
			continue;
		}

		const SItemDefinition* pItemDefinition = gEnv->pGame->GetItemDefinitionByClass(pItemClass);
		if (pItemDefinition != nullptr)
		{
			if (pItemDefinition->Type == EItemType::CargoGrid)
			{
				const SInventoryContainerComponentParams* pInventoryParams = pItemClass->GetComponentParams<SInventoryContainerComponentParams>(IInventoryContainerComponent::GetClassComponentId());
				if (pInventoryParams != nullptr)
				{
					const SInventoryContainerDef* pContainerDef = pInventoryParams->m_containerParams.GetRootStruct();
					const int64 gridCapacityMicroSCU = pContainerDef != nullptr ? pContainerDef->capacity.GetMicroCargoUnits() : 0;
					totalCargoAmount += SCargoAmount(SMicroCargoUnit(gridCapacityMicroSCU));
				}
			}

			if (pItemDefinition->Type == EItemType::Container && pItemDefinition->SubType == EItemSubType::Cargo)
			{
				const SResourceContainerParams* pResourceContainerParams = pItemClass->GetComponentParams<SResourceContainerParams>(IEntityComponentResourceContainer::GetClassComponentId());
				if (pResourceContainerParams != nullptr)
				{
					totalCargoAmount += SCargoAmount(SMicroCargoUnit(pResourceContainerParams->capacity->GetMicroCargoUnits()));
				}
			}
		}

		if (!pItemClass->ContainsComponent(IEntityComponentDefaultLoadout::GetClassComponentId()))
		{
			pendingItems.insert(pendingItems.end(), itemParams.items.begin(), itemParams.items.end());
			continue;
		}

		const SEntityComponentDefaultLoadoutParams* pItemLoadoutParams = pItemClass->GetComponentParams<SEntityComponentDefaultLoadoutParams>(IEntityComponentDefaultLoadout::GetClassComponentId());
		if (pItemLoadoutParams != nullptr && pItemLoadoutParams->GetLoadout() != nullptr)
		{
			const SItemPortLoadoutParams* pItemLoadout = pItemLoadoutParams->GetLoadout();
			pendingItems.insert(pendingItems.end(), pItemLoadout->items.begin(), pItemLoadout->items.end());
		}

		pendingItems.insert(pendingItems.end(), itemParams.items.begin(), itemParams.items.end());
	}

	const SCargoAmount emptyCargoAmount(SMicroCargoUnit(0));
	if (totalCargoAmount != emptyCargoAmount)
	{
		CryAutoWriteLock<CIGRWLock> lock(m_lock);
		m_classPtrCargoAmountMap[pEntityClass] = totalCargoAmount;
	}

	return true;
}

void CCargoSystem::RegisterResources()
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const CTimeValue startTime = gEnv->pTimer->GetAsyncTime();

	IDataCore* pDataCore = gEnv->pSystem->GetIDataCore();
	pDataCore->ForEachRecord<SResourceType>("ResourceType", PROFILE_GAME_CARGO, [this](DataCoreRecordRef<SResourceType> resourceType)
	{
		const CryGUID resourceGUID = resourceType.GetGUID();
		const uint32 resourceCRC = CCrc32::Compute(resourceType.GetName().c_str());
		CryAutoWriteLock<CIGRWLock> lock(m_lock);
		m_resourceGUIDCrcMap.emplace(resourceCRC, resourceGUID);
	});

	const CTimeValue elapsedTime = gEnv->pTimer->GetAsyncTime() - startTime;
	CryLog("Registered resource GUIDs in %fs", elapsedTime.GetSecondsAsDouble());
}

void CCargoSystem::RegisterVehicleDefaultCargo()
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const CTimeValue startTime = gEnv->pTimer->GetAsyncTime();
	uint32 registeredVehicleCount = 0;

	if (gEnv != nullptr && gEnv->pEntitySystem != nullptr && gEnv->pEntitySystem->GetClassRegistry() != nullptr)
	{
		IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();
		pClassRegistry->ForEachEntityClass([this, &registeredVehicleCount](const IEntityClass* pEntityClass)
		{
			if (RegisterShipDefaultCargoCapacity(pEntityClass))
			{
				++registeredVehicleCount;
			}
			return true;
		});
	}

	CRY_ASSERT(m_classPtrCargoAmountMap.size() > 0);

	const CTimeValue elapsedTime = gEnv->pTimer->GetAsyncTime() - startTime;
	CIG_TRACE_INFO(
		{ ETraceTag::Cargo },
		"Registering vehicle default cargo",
		"Registered $$ vehicles default cargo in $$.",
		registeredVehicleCount,
		elapsedTime.GetSecondsAsDouble());
}

CryGUID CCargoSystem::FindResource(uint32 resourceCRC) const
{
	CryAutoReadLock<CIGRWLock> lock(m_lock);
	const std::unordered_map<uint32, CryGUID>::const_iterator resourceIt = m_resourceGUIDCrcMap.find(resourceCRC);
	if (resourceIt == m_resourceGUIDCrcMap.end())
	{
		return CryGUID::Null();
	}

	return resourceIt->second;
}

SCargoAmount CCargoSystem::FindShipDefaultCargoCapacity(const IEntityClass* pEntityClass) const
{
	CryAutoReadLock<CIGRWLock> lock(m_lock);
	const std::unordered_map<const IEntityClass*, SCargoAmount>::const_iterator capacityIt = m_classPtrCargoAmountMap.find(pEntityClass);
	if (capacityIt == m_classPtrCargoAmountMap.end())
	{
		return SCargoAmount(SMicroCargoUnit(0));
	}

	return capacityIt->second;
}

void AppendResourceContainerEntityData(const EntityGraph::SEntityGraphQueryResult& data, std::vector<EntityGraph::SPersistentEntityData>& outData, const std::vector<SInventoryContainerManagerData>& excludeData)
{
	for (const EntityGraph::SEntityGraphQueryResultEntry& entry : data.entities)
	{
		const IEntityClass* pEntityClass = entry.entityData.GetClass();
		if (pEntityClass == nullptr)
		{
			continue;
		}

		if (!pEntityClass->ContainsComponent(IEntityComponentResourceContainer::GetClassComponentId()))
		{
			continue;
		}

		bool bIsExcluded = false;
		for (const SInventoryContainerManagerData& containerData : excludeData)
		{
			for (const SInventoryContainerManagerEntry& containerEntry : containerData.entries)
			{
				if (entry.entityData.m_entityGEID == containerEntry.itemGEID)
				{
					bIsExcluded = true;
					break;
				}
			}

			if (bIsExcluded)
			{
				break;
			}
		}

		if (bIsExcluded)
		{
			continue;
		}

		outData.push_back(entry.entityData);
	}
}

bool CCargoSystem::AsyncProcessLooseItemAndResourceContainerRequest(uint64 requestId, EntityId entityId)
{
	IEntityPtr pVehicleEntity = gEnv->pEntitySystem->GetEntityPtr(entityId);
	if (pVehicleEntity && !pVehicleEntity->IsStowed() && pVehicleEntity->GetZone() != nullptr && pVehicleEntity->GetInternalZone() != nullptr)
	{
		SWriteLockedValue<TGetRequests> getRequests(m_getRequests);
		TGetRequests::iterator requestIt = getRequests->find(requestId);
		if (requestIt == getRequests->end())
		{
			return false;
		}

		static const STag resourceContainerTag = gEnv->pTagDatabase->GetTagFromFullName("Engine.Components.EntityComponentResourceContainer");
		static const STag fuelTankTag = gEnv->pTagDatabase->GetTagFromFullName("Engine.Components.SCItemFuelTank");

		CTagsDNF cargoResourceContainerTagsDNF;
		cargoResourceContainerTagsDNF.AddPositiveTag(0, resourceContainerTag);
		cargoResourceContainerTagsDNF.AddNegativeTag(0, fuelTankTag);

		std::shared_ptr<std::vector<SInventoryContainerManagerEntry>> pLooseEntries = std::make_shared<std::vector<SInventoryContainerManagerEntry>>();
		const IZone* pInternalZone = pVehicleEntity->GetInternalZone();
		SZoneQuery zoneQuery(pVehicleEntity->GetSolarSystemZoneHandle(), cargoResourceContainerTagsDNF, pInternalZone, "Zone Vehicle Query");
		CRY_ASSERT_MESSAGE(gEnv->pZoneSystem->GetZone(pInternalZone->GetZoneID()) != nullptr, "Requested zone is either invalid or owned by a deleted entity!");

		gEnv->pEntitySystem->QueryEntities(zoneQuery, [entityId, pLooseEntries](const SZoneQueryObjectResult& rResult)
		{
			IEntity* pEntity = rResult.pEntity;
			if (pEntity == nullptr)
			{
				return;
			}

			const CEntityComponentResourceContainerPtr pResourceContainer = pEntity->GetComponent<CEntityComponentResourceContainer>();
			if (!pResourceContainer)
			{
				return;
			}

			const EntityId parentId = pResourceContainer->GetEntity()->GetParentId();
			if (parentId != entityId)
			{
				return;
			}

			SInventoryContainerManagerEntry looseEntry;
			looseEntry.m_tags = CTagList(pEntity->GetTags());
			looseEntry.itemGEID = pEntity->GetGEID();
			looseEntry.m_inventoryId = SInventoryId::Container(entityId);
			pLooseEntries->push_back(std::move(looseEntry));
		}, false);

		requestIt->second.data.emplace_back();
		requestIt->second.data.back().entries = std::move(*pLooseEntries);
		return true;
	}

	ICigServices* pExternalServices = gEnv->pCIGServices->GetExternal();
	if (pExternalServices == nullptr)
	{
		return false;
	}

	IInventoryApi* pInventoryApi = pExternalServices->GetInventoryApi();
	if (pInventoryApi == nullptr)
	{
		return false;
	}

	EntityGraph::SEntityGraphQueryFilterParams filterParams;
	filterParams.AddItemType(EItemType::Container, EItemSubType::Cargo);

	std::vector<EntityId, TempAllocator<EntityId>> rootEntityIds;
	rootEntityIds.push_back(entityId);

	CFuture<CigResult<EntityGraph::SEntityGraphQueryResult, CigError>> queryFuture = pInventoryApi->AsyncQueryEntities(rootEntityIds, filterParams, "?");
	queryFuture.OnResolved([this, requestId, entityId](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		SWriteLockedValue<TGetRequests> getRequests(m_getRequests);
		TGetRequests::iterator requestIt = getRequests->find(requestId);
		if (requestIt == getRequests->end())
		{
			return;
		}

		std::vector<EntityGraph::SPersistentEntityData> looseResourceContainers;
		if (result)
		{
			AppendResourceContainerEntityData(result.GetValue(), looseResourceContainers, requestIt->second.data);
		}
		else
		{
			IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(entityId);
			CIG_TRACE_WARNING(
				{ ETraceTag::Cargo },
				"[$$] Failed to AsyncQueryEntities container for [entity:$$] with Error: $$",
				"CCargoSystem::AsyncGetCargo_DGS",
				pEntity ? pEntity->GetName() : "Unknown Entity",
				result.GetError());
		}

		SRequestGetData& request = requestIt->second;
		CRY_ASSERT(request.callback);
		request.callback(requestId, EInventoryContainerRequestResult::Success, std::move(request.containerIds), std::move(request.data), std::move(request.occlusionMap), std::move(looseResourceContainers));
		DeleteRequest(requestId);
	}).Detach();

	return true;
}

uint64 CCargoSystem::AsyncGetCargo_DGS(EntityId entityId, TGetCargoCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const uint64 requestId = ++m_requestId;
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncGetCargo_DGS] entityId[$$] requestId[$$]", entityId, requestId);
	}

	IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(entityId);
	if (pEntity && !pEntity->IsServerAuthoritative())
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "calling server func on non server [entity:$$]", pEntity);
		return kInvalidCargoRequestId;
	}

	if (!callback)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "Trying to get cargo for [entity:$$] without callback", pEntity);
		return kInvalidCargoRequestId;
	}

	AsyncRetrieveAllInventoryContainersAndOcclusionForEntity(entityId, [this, requestId, entityId, callback = std::move(callback)](TInventoryContainers&& containerNodes, TOcclusionMap&& occlusionMap) mutable
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO(
				{ ETraceTag::Cargo },
				"[CargoSystem] [AsyncGetCargo_DGS :: auto getFn] requestId [$$] entityId[$$] containerNodes.size[$$] occlusionMap.size[$$]",
				requestId,
				entityId,
				containerNodes.size(),
				occlusionMap.size());
		}

		SWriteLockedValue<TGetRequests> getRequests(m_getRequests);
		SRequestGetData newRequest;
		newRequest.containerCount = static_cast<uint32>(containerNodes.size());
		newRequest.occlusionMap = std::move(occlusionMap);
		TGetRequests::iterator requestIt = getRequests->insert(std::make_pair(requestId, std::move(newRequest))).first;
		requestIt->second.callback = std::move(callback);

		if (containerNodes.empty())
		{
			if (AsyncProcessLooseItemAndResourceContainerRequest(requestId, entityId))
			{
				return;
			}

			SRequestGetData& request = requestIt->second;
			CRY_ASSERT(request.callback);
			request.callback(requestId, EInventoryContainerRequestResult::Success, std::move(request.containerIds), std::move(request.data), std::move(request.occlusionMap), std::vector<EntityGraph::SPersistentEntityData>());
			getRequests->erase(requestIt);
			return;
		}

		IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
		for (const std::pair<EntityId, const IEntityClass*>& containerNode : containerNodes)
		{
			const IEntityClass* pClass = containerNode.second;
			CRY_ASSERT(pClass != nullptr);

			const SInventoryContainerComponentParams* pParams = pClass->GetComponentParams<SInventoryContainerComponentParams>(IInventoryContainerComponent::GetClassComponentId());
			CRY_ASSERT(pParams);
			if (pParams == nullptr)
			{
				continue;
			}

			const CryGUID inventoryClassGUID = pClass->GetClassGUID();
			SInventoryEntityQuery query;
			GetEntireInventoryQuery(*pInventoryManager, query, SInventoryId::Container(containerNode.first));
			pInventoryManager->AsyncQueryInventoryData(query, pParams->m_containerParams.GetGUID(), [this, requestId, entityId](uint64, EInventoryContainerRequestResult result, const SInventoryContainerManagerData& data)
			{
				CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

				if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
				{
					CIG_TRACE_INFO(
						{ ETraceTag::Cargo },
						"[CargoSystem] [AsyncGetCargo_DGS :: AsyncQueryInventoryData] requestId [$$] entityId[$$] result[$$] data.entries.size[$$]",
						requestId,
						entityId,
						SerializedMetaDataEnumLookupFromValue(result),
						data.entries.size());
				}

				SWriteLockedValue<TGetRequests> requests(m_getRequests);
				TGetRequests::iterator requestIt = requests->find(requestId);
				if (requestIt == requests->end())
				{
					return;
				}

				SRequestGetData& request = requestIt->second;
				if (result != EInventoryContainerRequestResult::Success)
				{
					IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(entityId);
					CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] Failed to retrieve inventory container for [entity:$$]", "CCargoSystem::AsyncGetCargo_DGS", pEntity ? pEntity->GetName() : "Unknown Entity");
					CRY_ASSERT(request.callback);
					request.callback(requestId, result, std::vector<EntityId>(), std::vector<SInventoryContainerManagerData>(), TOcclusionMap(), std::vector<EntityGraph::SPersistentEntityData>());
					DeleteRequest(requestId);
					return;
				}

				request.containerIds.push_back(data.inventoryId.GetEntityId());
				request.data.push_back(data);
				CRY_ASSERT(requestIt->second.containerIds.size() == requestIt->second.data.size());
				if (request.data.size() < request.containerCount)
				{
					return;
				}

				if (AsyncProcessLooseItemAndResourceContainerRequest(requestId, entityId))
				{
					return;
				}

				IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(entityId);
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] Failed to handle callback for [entity:$$][id:$$]", "CCargoSystem::AsyncGetCargo_DGS", pEntity ? pEntity->GetName() : "Unknown Entity", requestId);
				CRY_ASSERT(request.callback);
				request.callback(requestId, EInventoryContainerRequestResult::Failure, std::move(request.containerIds), std::move(request.data), std::move(request.occlusionMap), std::vector<EntityGraph::SPersistentEntityData>());
				requests->erase(requestIt);
			}, [](uint64, EInventoryContainerRequestResult, std::vector<EntityId>&&)
			{
			});
		}
	});

	return requestId;
}

uint64 CCargoSystem::AsyncGetCargo_Client(EntityId entityId, TGetCargoClientCallback&& callback)
{
	if (!callback)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "No valid callback for [entity:$$]", entityId);
		return kInvalidCargoRequestId;
	}

	const uint64 requestId = ++m_requestId;
	EntityId clientId;
	gEnv->pGame->GetIGameFramework()->GetClientEntityId(clientId);

	IEntity* pClientEntity = gEnv->pEntitySystem->GetEntity(clientId);
	if (pClientEntity != nullptr)
	{
		const CEntityComponentCargoInterfacePtr pCargoInterface = pClientEntity->GetComponent<CEntityComponentCargoInterface>();
		if (pCargoInterface)
		{
			SWriteLockedValue<TGetClientRequests> clientRequests(m_getRequestsClient);
			SRequestGetDataClient newRequest;
			newRequest.callback = std::move(callback);
			clientRequests->insert(std::make_pair(requestId, std::move(newRequest)));

			SCEvt_Cargo_GetRequest_Client getRequestEvent;
			getRequestEvent.requestId = requestId;
			getRequestEvent.vehicleId = entityId;
			gEnv->pEntitySystem->QueueEventToComponent(pCargoInterface.get(), getRequestEvent);
			return requestId;
		}
	}

	CRY_ASSERT(callback);
	callback(kInvalidCargoRequestId, EInventoryContainerRequestResult::Failure, std::vector<EntityId>(), std::vector<SInventoryContainerManagerData>(), TOcclusionMap(), std::vector<EntityGraph::SPersistentEntityData>(), SCargoAmount(), SCargoAmount(), SCargoAmount());
	return kInvalidCargoRequestId;
}

void CCargoSystem::GetCargoResponse_Client(uint64 requestId, EInventoryContainerRequestResult result, std::vector<EntityId>&& containerIds, std::vector<SInventoryContainerManagerData>&& data, TOcclusionMap&& occlusionMap, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerData, SCargoAmount capacity, SCargoAmount occupancyRaw, SCargoAmount occupancyEffective)
{
	SWriteLockedValue<TGetClientRequests> clientRequests(m_getRequestsClient);
	TGetClientRequests::iterator requestIt = clientRequests->find(requestId);
	if (requestIt == clientRequests->end())
	{
		return;
	}

	TGetCargoClientCallback& callback = requestIt->second.callback;
	if (callback)
	{
		callback(requestId, result, std::move(containerIds), std::move(data), std::move(occlusionMap), std::move(looseContainerData), capacity, occupancyRaw, occupancyEffective);
	}

	DeleteRequest(requestId);
}

IEntityComponentResourceContainer::SGlobalState* CCargoSystem::GetResourceContainerGlobalState() const
{
	return g_pResourceContainerGlobalState;
}

uint64 CCargoSystem::AsyncGetTotalCargoCapacityAndOccupancy(EntityId parentEntityId, TCapacityCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const uint64 requestId = ++m_requestId;
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncGetTotalCargoCapacityAndOccupancy] entityId[$$] requestId[$$]", parentEntityId, requestId);
	}

	if (!callback)
	{
		CIG_TRACE_ERROR(
			{ ETraceTag::Cargo },
			"Invalid callback passed to [$$], failed for parentEntityId [$$], requestId[$$]",
			"CCargoSystem::AsyncGetTotalCargoCapacityAndOccupancy",
			parentEntityId,
			requestId);
		return kInvalidCargoRequestId;
	}

	if (parentEntityId == INVALID_ENTITYID)
	{
		CIG_TRACE_ERROR(
			{ ETraceTag::Cargo },
			"[$$] Called with an invalid entity id! requestId[$$]",
			"CCargoSystem::AsyncGetTotalCargoCapacityAndOccupancy",
			requestId);
		callback(kInvalidCargoRequestId, ECargoQueryCapacityResult::InvalidParentEntityId, SCargoAmount(), SCargoAmount(), SCargoAmount(), std::vector<EntityGraph::SPersistentEntityData>(), std::vector<SGridCapacityAndOccupancy>());
		return kInvalidCargoRequestId;
	}

	const uint64 getCargoRequestId = AsyncGetCargo_DGS(parentEntityId, [this, requestId, parentEntityId](uint64 getCargoRequestId, EInventoryContainerRequestResult queryCargoResult, std::vector<EntityId>&& containerIds, std::vector<SInventoryContainerManagerData>&& rrCargo, TOcclusionMap&& occlusionMap, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		SWriteLockedValue<TTotalCapacityRequests> requests(m_totalCapacityAndOccupancyRequests);
		TTotalCapacityRequests::iterator it = requests->find(requestId);
		if (it == requests->end())
		{
			return;
		}

		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO(
				{ ETraceTag::Cargo },
				"[CargoSystem] [AsyncGetTotalCargoCapacityAndOccupancy : AsyncGetCargo_DGS] entityId[$$] requestId[$$] result[$$]",
				parentEntityId,
				requestId,
				SerializedMetaDataEnumLookupFromValue(queryCargoResult));
		}

		CRY_ASSERT(containerIds.size() == rrCargo.size());

		if (queryCargoResult != EInventoryContainerRequestResult::Success)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] AsyncGetCargo query Failed for parent entity id [$$] with the error [$$]",
				"CCargoSystem::AsyncGetTotalCargoCapacityAndOccupancy",
				parentEntityId,
				SerializedMetaDataEnumLookupFromValue(queryCargoResult));
			DispatchAndDeleteRequest(requestId, requests, ECargoQueryCapacityResult::GetCargoFailed, SCargoAmount(), SCargoAmount(), SCargoAmount(), std::vector<EntityGraph::SPersistentEntityData>(), std::vector<SGridCapacityAndOccupancy>());
			return;
		}

		SCargoAmount totalOccupancy_Raw;
		SCargoAmount totalOccupancy_Effective;
		SCargoAmount totalCargoContainerCapacity;
		CRY_ASSERT(it->second.getCargoRequest == getCargoRequestId);

		std::vector<SGridCapacityAndOccupancy> gridCapacitiesAndOccupancies;
		gridCapacitiesAndOccupancies.reserve(containerIds.size());
		IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();

		for (size_t i = 0; i < rrCargo.size(); ++i)
		{
			const SInventoryContainerManagerData& containerData = rrCargo[i];
			const IEntityClass* pCargoClass = pClassRegistry->FindClass(containerData.containerClassGUID);
			if (pCargoClass == nullptr)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] cargo class is null! Failed for parent id [$$]", "CCargoSystem::AsyncGetTotalCargoCapacityAndOccupancy", parentEntityId);
				DispatchAndDeleteRequest(requestId, requests, ECargoQueryCapacityResult::CargoClassInvalid, SCargoAmount(), SCargoAmount(), SCargoAmount(), std::vector<EntityGraph::SPersistentEntityData>(), std::vector<SGridCapacityAndOccupancy>());
				return;
			}

			const SInventoryContainerComponentParams* pInventoryParams = pCargoClass->GetComponentParams<SInventoryContainerComponentParams>(IInventoryContainerComponent::GetClassComponentId());
			if (pInventoryParams == nullptr)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] inventory params are null! Failed for parent id [$$]", "CCargoSystem::AsyncGetTotalCargoCapacityAndOccupancy", parentEntityId);
				DispatchAndDeleteRequest(requestId, requests, ECargoQueryCapacityResult::InventoryParamsInvalid, SCargoAmount(), SCargoAmount(), SCargoAmount(), std::vector<EntityGraph::SPersistentEntityData>(), std::vector<SGridCapacityAndOccupancy>());
				return;
			}

			const SInventoryContainerDef* pContainerDef = pInventoryParams->m_containerParams.GetRootStruct();
			const SInventoryOpenContainerTypeDef* pOpenInventoryParams = pContainerDef != nullptr ? pContainerDef->GetOpenInventoryParams() : nullptr;
			if (pOpenInventoryParams == nullptr)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] open inventory params are null! Failed for parent id [$$]", "pOpenInvParams != nullptr", parentEntityId);
				DispatchAndDeleteRequest(requestId, requests, ECargoQueryCapacityResult::InventoryParamsInvalid, SCargoAmount(), SCargoAmount(), SCargoAmount(), std::vector<EntityGraph::SPersistentEntityData>(), std::vector<SGridCapacityAndOccupancy>());
				return;
			}

			CRY_ASSERT(i < rrCargo.size() && i < containerIds.size());
			const EntityId cargoGridId = containerIds[i];
			const SCargoAmount capacity(SMicroCargoUnit(pContainerDef->capacity.GetMicroCargoUnits()));

			SCargoAmount occupancy_Raw;
			for (const SInventoryContainerManagerEntry& entry : containerData.entries)
			{
				const Vec3 itemDimensions = entry.GetOccupancyDimensions();
				occupancy_Raw += InventoryUtils::GetGridAlignedOccupancy(itemDimensions);
			}

			SCargoAmount occupancy_Effective(SStandardCargoUnit(std::ceil(occupancy_Raw.GetStandardCargoUnits())));
			const TOcclusionMap::const_iterator occlusionIt = occlusionMap.find(cargoGridId);
			if (occlusionIt != occlusionMap.end() && !occlusionIt->second.empty())
			{
				occupancy_Effective = ContainerPacking::ComputeOcclusionEffectiveOccupancy_SCU(*pOpenInventoryParams, occlusionIt->second, occupancy_Effective);
				CRY_ASSERT(occupancy_Effective <= capacity);
			}

			totalOccupancy_Raw += occupancy_Raw;
			totalOccupancy_Effective += occupancy_Effective;
			totalCargoContainerCapacity += capacity;

			SGridCapacityAndOccupancy gridEntry;
			gridEntry.cargoGridId = cargoGridId;
			gridEntry.cargoGridClass = pCargoClass->GetClassGUID();
			gridEntry.capacity = capacity;
			gridEntry.occupancy_Raw = occupancy_Raw;
			gridEntry.occupancy_Effective = occupancy_Effective;
			gridCapacitiesAndOccupancies.push_back(gridEntry);
		}

		for (const SGridCapacityAndOccupancy& rGridEntry : gridCapacitiesAndOccupancies)
		{
			CRY_ASSERT(rGridEntry.capacity > 0);
			CRY_ASSERT(rGridEntry.cargoGridClass != CryGUID::Construct(0,0));
			CRY_ASSERT(rGridEntry.cargoGridId != INVALID_ENTITYID);
			CRY_ASSERT(rGridEntry.occupancy_Effective >= 0);
			CRY_ASSERT(rGridEntry.occupancy_Raw >= 0);
		}

		if (totalOccupancy_Raw > totalCargoContainerCapacity)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] computed raw occupancy is greater than capacity!? Failed for parent id [$$]", "totalOccupancy_Raw >= totalCapacity", parentEntityId);
			DispatchAndDeleteRequest(requestId, requests, ECargoQueryCapacityResult::OccupancyExceedsCapacity, SCargoAmount(), SCargoAmount(), SCargoAmount(), std::vector<EntityGraph::SPersistentEntityData>(), std::vector<SGridCapacityAndOccupancy>());
			return;
		}

		if (totalOccupancy_Effective > totalCargoContainerCapacity)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] computed effective occupancy is greater than capacity!? Failed for parent id [$$]", "totalOccupancy_Effective >= totalCapacity", parentEntityId);
			DispatchAndDeleteRequest(requestId, requests, ECargoQueryCapacityResult::OccupancyExceedsCapacity, SCargoAmount(), SCargoAmount(), SCargoAmount(), std::vector<EntityGraph::SPersistentEntityData>(), std::vector<SGridCapacityAndOccupancy>());
			return;
		}

		DispatchAndDeleteRequest(requestId, requests, ECargoQueryCapacityResult::Success, totalCargoContainerCapacity, totalOccupancy_Raw, totalOccupancy_Effective, std::move(looseContainerNodes), std::move(gridCapacitiesAndOccupancies));
	});

	SWriteLockedValue<TTotalCapacityRequests> requests(m_totalCapacityAndOccupancyRequests);
	if (getCargoRequestId == kInvalidCargoRequestId)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] AsyncGetCargo_DGS failed.", "AsyncGetTotalCargoCapacityAndOccupancy");
		return kInvalidCargoRequestId;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] Inserting request, requestId[$$] getCargoRequestId[$$]", requestId, getCargoRequestId);
	}

	SRequestTotalCapacityAndOccupancyData newRequest;
	newRequest.callback = std::move(callback);
	newRequest.getCargoRequest = getCargoRequestId;
	requests->insert(std::make_pair(requestId, std::move(newRequest)));
	return requestId;
}

uint64 CCargoSystem::AsyncAddResourcesToCargoGrids_DGS(EntityId parentEntityId, EntityId legalOwnerId, std::vector<ICargoSystem::SResourceQuantityEntry>&& addedResources, TAddResourcesCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	CRY_ASSERT(gEnv->bServer);
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] should never be invoked on non-authoritative server! Failed for parent id [$$]", "CCargoSystem::AsyncAddResourcesToCargoGrids_DGS", parentEntityId);
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoAddResourcesResult::NonAuthoritative);
		return kInvalidCargoRequestId;
	}

	if (parentEntityId == INVALID_ENTITYID)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] Called with an invalid entity id!", "CCargoSystem::AsyncAddResourcesToCargoGrids_DGS");
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoAddResourcesResult::InvalidParentEntityId);
		return kInvalidCargoRequestId;
	}

	for (const ICargoSystem::SResourceQuantityEntry& resourceEntry : addedResources)
	{
		const DataCoreRecordRef<SResourceType> resourceType(resourceEntry.resourceInstance.m_resource);
		if (resourceType.GetRootStruct() == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Invalid Resource GUID in request! Failed for parent id [$$] for the resource guid [$$]",
				"CCargoSystem::AsyncAddResourcesToCargoGrids_DGS",
				parentEntityId,
				resourceEntry.resourceInstance.m_resource);
			CRY_ASSERT(callback);
			callback(kInvalidCargoRequestId, ECargoAddResourcesResult::ResourceTypeInvalid);
			return kInvalidCargoRequestId;
		}

		if (resourceEntry.quantity.GetMicroCargoUnits() <= 0)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Invalid Resource quantity in request! Failed for parent id [$$] for the resource guid [$$] with the quantity request of [$$] SCUs",
				"CCargoSystem::AsyncAddResourcesToCargoGrids_DGS",
				parentEntityId,
				resourceEntry.resourceInstance.m_resource,
				resourceEntry.quantity.GetFractionalStandardCargoUnits());
			CRY_ASSERT(callback);
			callback(kInvalidCargoRequestId, ECargoAddResourcesResult::ResourceQuantityInvalid);
			return kInvalidCargoRequestId;
		}

		if (resourceEntry.resourceInstance.m_quality.m_storage > 1000)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Invalid Resource quality in request! Failed for parent id [$$] for the resource guid [$$] with the quality request of [$$] Q",
				"CCargoSystem::AsyncAddResourcesToCargoGrids_DGS",
				parentEntityId,
				resourceEntry.resourceInstance.m_resource,
				resourceEntry.resourceInstance.m_quality.m_storage);
			CRY_ASSERT(callback);
			callback(kInvalidCargoRequestId, ECargoAddResourcesResult::ResourceQualityInvalid);
			return kInvalidCargoRequestId;
		}
	}

	const uint64 requestId = ++m_requestId;
	const uint64 capacityAndOccupancyRequestId = AsyncGetTotalCargoCapacityAndOccupancy(parentEntityId, [this, requestId, parentEntityId, legalOwnerId, addedResources = std::move(addedResources)](uint64 capacityAndOccupancyRequestId, ECargoQueryCapacityResult capacityAndOccupancyQueryResult, const SCargoAmount& totalCapacity, const SCargoAmount& totalOccupancy_Raw, const SCargoAmount& totalOccupancy_Effective, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes, std::vector<SGridCapacityAndOccupancy>&& gridCapacitiesAndOccupancies)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		SWriteLockedValue<TAddResourcesRequests> requests(m_addResourcesRequests);
		TAddResourcesRequests::iterator wIt = requests->find(requestId);
		if (wIt == requests->end())
		{
			return;
		}

		CRY_ASSERT(wIt->second.capacityAndOccupancyRequest == capacityAndOccupancyRequestId);

		if (capacityAndOccupancyQueryResult != ECargoQueryCapacityResult::Success)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Capacity query Failed for parent id [$$] with the error [$$]",
				"CCargoSystem::AsyncAddResourcesToCargoGrids_DGS",
				parentEntityId,
				SerializedMetaDataEnumLookupFromValue(capacityAndOccupancyQueryResult));
			DispatchAndDeleteRequest(requestId, requests, ECargoAddResourcesResult::CargoCapacityQueryFailed);
			return;
		}

		std::sort(gridCapacitiesAndOccupancies.begin(), gridCapacitiesAndOccupancies.end(), [](const SGridCapacityAndOccupancy& a, const SGridCapacityAndOccupancy& b)
		{
			return (a.capacity - a.occupancy_Effective) > (b.capacity - b.occupancy_Effective);
		});

		SCargoAmount totalRequestedOccupancy;
		SCargoAmount totalRequestedOccupancy_CeiledByBox;
		for (const ICargoSystem::SResourceQuantityEntry& resourceEntry : addedResources)
		{
			totalRequestedOccupancy += resourceEntry.quantity;
			const SCargoAmount quantityCeiled(SStandardCargoUnit(std::ceil(resourceEntry.quantity.GetStandardCargoUnits())));
			totalRequestedOccupancy_CeiledByBox += quantityCeiled;
		}

		const SCargoAmount ceiledOccupancy = totalRequestedOccupancy_CeiledByBox + totalOccupancy_Effective;
		if (ceiledOccupancy > totalCapacity)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Insufficient storage for request! [occupancy:$$] [requested_occupancy:$$] [capacity:$$] Failed for parent id [$$]",
				"(totalRequestedOccupancy_CeiledByBox + totalOccupancy_Effective) >= totalCapacity",
				ceiledOccupancy.GetStandardCargoUnits(),
				totalRequestedOccupancy_CeiledByBox.GetStandardCargoUnits(),
				totalCapacity.GetStandardCargoUnits(),
				parentEntityId);
			DispatchAndDeleteRequest(requestId, requests, ECargoAddResourcesResult::InsufficientStorage);
			return;
		}

		IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(parentEntityId);
		const IEntityClass* pParentClass = pParentEntity ? pParentEntity->GetClass() : nullptr;

		ContainerPacking::SPackingPlan packingPlan;
		const ECargoPackingResult packingResult = CargoPacking::GeneratePackedResourceRequests(parentEntityId, legalOwnerId, pParentClass, gridCapacitiesAndOccupancies, addedResources, CargoPacking::eRPF_None, packingPlan);
		if (packingResult != ECargoPackingResult::Success)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] GeneratePackedResourceRequests Failed for parent id [$$] with the error [$$]",
				"CCargoSystem::AsyncAddResourcesToCargoGrids_DGS",
				parentEntityId,
				SerializedMetaDataEnumLookupFromValue(packingResult));
			DispatchAndDeleteRequest(requestId, requests, ECargoAddResourcesResult::PackingFailed);
			return;
		}

		CRY_ASSERT(packingPlan.containers.size() == gridCapacitiesAndOccupancies.size());

		SRequestAddResourcesData& request = wIt->second;
		IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
		for (ContainerPacking::SContainer& rContainer : packingPlan.containers)
		{
			if (rContainer.items.size() == rContainer.numEntriesBeforePacking)
			{
				continue;
			}

			std::vector<SCreateEntityToInventoryRequest, TempAllocator<SCreateEntityToInventoryRequest>> creationRequests;
			SCreatedItems createdItems;
			createdItems.containerId = rContainer.containerId;
			rContainer.ForEachPackedEntry([&creationRequests, &createdItems](ContainerPacking::SItem& rPackedEntry)
			{
				if (!rPackedEntry.resourceValueMap.empty())
				{
					if (rPackedEntry.creationRequest.pSnapshot == nullptr)
					{
						rPackedEntry.creationRequest.pSnapshot = gEnv->pEntitySystem->CreateSnapshot();
					}

					const SResourceCrcState crcState(rPackedEntry.resourceValueMap, SResourceCrcState::INIT);
					rPackedEntry.creationRequest.pSnapshot->Set("rsrccntr.map", static_cast<ESerializedVariableFilterFlags>(69), crcState);
				}

				CRY_ASSERT(rPackedEntry.creationRequest.targetRank != kInvalidInventoryContainerItemRank);
				SCreatedItemValueMaps valueMaps;
				valueMaps.creationIndex = creationRequests.size();
				valueMaps.classGUID = rPackedEntry.pEntityClass->GetClassGUID();
				valueMaps.resourceValueMap = rPackedEntry.resourceValueMap;
				createdItems.requestedValueMaps.push_back(std::move(valueMaps));
				creationRequests.push_back(rPackedEntry.creationRequest);
			});

			createdItems.numCreationRequests = creationRequests.size();
			const uint64 createGridItemRequestId = ++m_requestId;
			request.createCargoItemRequests.push_back(createGridItemRequestId);
			request.createdItems.push_back(std::move(createdItems));

			const EntityId cargoGridId = rContainer.containerId;
			pInventoryManager->AsyncCreateEntitiesToInventory(SInventoryId::Container(cargoGridId), creationRequests, [this, requestId, parentEntityId, createGridItemRequestId, cargoGridId](uint64, EInventoryContainerRequestResult createGridItemResult, std::vector<EntityId>&& createdEntityIds)
			{
				CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

				SWriteLockedValue<TAddResourcesRequests> addRequests(m_addResourcesRequests);
				TAddResourcesRequests::iterator it = addRequests->find(requestId);
				if (it == addRequests->end())
				{
					return;
				}

				if (createGridItemResult != EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncCreateGridItemsToEntity_Impl failed! Failed for parent id [$$], for cargoGridId [$$]", parentEntityId, cargoGridId);
					it->second.createdAllItems = false;
				}

				CRY_ASSERT(it->second.createCargoItemRequests.size() > 0);
				std::vector<uint64>::iterator requestIdIt = std::find(it->second.createCargoItemRequests.begin(), it->second.createCargoItemRequests.end(), createGridItemRequestId);
				const bool bErased = requestIdIt != it->second.createCargoItemRequests.end();
				CRY_ASSERT(bErased);
				if (bErased)
				{
					it->second.createCargoItemRequests.erase(requestIdIt);
				}

				bool bFoundGrid = false;
				for (SCreatedItems& createdItems : it->second.createdItems)
				{
					if (createdItems.containerId != cargoGridId)
					{
						continue;
					}

					bFoundGrid = true;
					if (createdItems.numCreationRequests != createdEntityIds.size())
					{
						CIG_TRACE_ERROR(
							{ ETraceTag::Cargo },
							"numCreationRequests($$) != createdEntityIds.size($$) Failed for parent id [$$], for cargoGridId [$$]",
							createdItems.numCreationRequests,
							createdEntityIds.size(),
							parentEntityId,
							cargoGridId);
						it->second.createdAllItems = false;
					}

					createdItems.createdEntityIds = std::move(createdEntityIds);
					break;
				}

				CRY_ASSERT(bFoundGrid);

				if (!it->second.createCargoItemRequests.empty())
				{
					return;
				}

				if (!it->second.createdAllItems)
				{
					CIG_TRACE_ERROR({ ETraceTag::Cargo }, "Failed to create all cargo grid items! Failed for parent id [$$]", parentEntityId);
					DispatchAndDeleteRequest(requestId, addRequests, ECargoAddResourcesResult::CreateItemsFailed);
					return;
				}

				CRY_ASSERT(it->second.createCargoItemRequests.empty());
				DispatchAndDeleteRequest(requestId, addRequests, ECargoAddResourcesResult::Success);
			});
		}

		if (request.createCargoItemRequests.empty())
		{
			DispatchAndDeleteRequest(requestId, requests, ECargoAddResourcesResult::Success);
		}
	});

	SWriteLockedValue<TAddResourcesRequests> requests(m_addResourcesRequests);
	if (capacityAndOccupancyRequestId == kInvalidCargoRequestId)
	{
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoAddResourcesResult::CargoCapacityQueryFailed);
		return kInvalidCargoRequestId;
	}

	SRequestAddResourcesData newRequest;
	newRequest.callback = std::move(callback);
	newRequest.capacityAndOccupancyRequest = capacityAndOccupancyRequestId;
	newRequest.legalOwnerId = legalOwnerId;
	requests->insert(std::make_pair(requestId, std::move(newRequest)));
	return requestId;
}

uint64 CCargoSystem::AsyncRemoveResourcesFromCargoGrids_DGS(EntityId parentEntityId, std::vector<ICargoSystem::SSellingResourceQuantityEntry>&& removedResources, const SInventoryId& affectedInventoryId, eastl::vector<EntityId>&& ownerIdAuthorizationList, TRemoveCallback&& callback)
{
	return AsyncRemoveCargo_DGS(parentEntityId, std::move(removedResources), std::vector<EntityId>(), affectedInventoryId, std::move(ownerIdAuthorizationList), std::move(callback));
}

void CCargoSystem::DestroyLooseItems(uint64 requestId)
{
	SWriteLockedValue<TRemoveResourcesRequests> requests(m_removeResourcesRequests);
	TRemoveResourcesRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveResourcesData& request = requestIt->second;
	if (request.looseEntityIds.empty())
	{
		DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::Success);
		return;
	}

	IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId);
	if (pParentEntity)
	{
		for (const EntityId looseEntityId : request.looseEntityIds)
		{
			if (gEnv->pEntitySystem->GetEntityPtr(looseEntityId))
			{
				continue;
			}

			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "DestroyLooseItems failed for parent entity id [$$] parent is spawned, but not all loose cargo is.", request.parentEntityId);
			DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::LooseCargoNotFound);
			return;
		}
	}

	eastl::vector<IEntityComponentResourceContainer::SResourcePromisePayload> promisePayloads;
	promisePayloads.reserve(request.looseEntityIds.size());
	std::vector<EntityGraph::SEntityDestroyParams> destroyParams;
	for (const EntityId looseEntityId : request.looseEntityIds)
	{
		EntityGraph::SEntityDestroyParams params;
		params.entityId = looseEntityId;
		destroyParams.push_back(params);
	}

	CRY_ASSERT(request.parentEntityId != INVALID_ENTITYID);
	IInventoryApi* pInventoryApi = gEnv->pCIGServices->GetExternal()->GetInventoryApi();
	CFuture<CigOptionalErrorResult<CigError>> destroyFuture = pInventoryApi->AsyncDestroyEntities(destroyParams, "CCargoSystem::DestroyLooseItems");
	request.deleteFutureHandle = destroyFuture.OnResolved([this, requestId](CigOptionalErrorResult<CigError>&& result)
	{
		SWriteLockedValue<TRemoveResourcesRequests> removeRequests(m_removeResourcesRequests);
		TRemoveResourcesRequests::iterator it = removeRequests->find(requestId);
		if (it == removeRequests->end())
		{
			return;
		}

		if (!result)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncDestroyEntities failed for parent entity id [$$] with the error: $$", it->second.parentEntityId, result.GetError());
			DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::DestroyLooseCargoFailed);
			return;
		}

		DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::Success);
	});
}

void CCargoSystem::DestroyLooseEntities(uint64 requestId)
{
	SWriteLockedValue<TRemoveEntityClassRequests> requests(m_removeEntityClassRequests);
	TRemoveEntityClassRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveEntityClassData& request = requestIt->second;
	if (request.looseEntityIds.empty())
	{
		DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::Success);
		return;
	}

	IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId);
	if (pParentEntity)
	{
		for (const EntityId looseEntityId : request.looseEntityIds)
		{
			if (gEnv->pEntitySystem->GetEntityPtr(looseEntityId))
			{
				continue;
			}

			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "DestroyLooseItems failed for parent entity id [$$] parent is spawned, but not all loose cargo is.", request.parentEntityId);
			DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::LooseCargoNotFound);
			return;
		}
	}

	eastl::vector<IEntityComponentResourceContainer::SResourcePromisePayload> promisePayloads;
	promisePayloads.reserve(request.looseEntityIds.size());
	std::vector<EntityGraph::SEntityDestroyParams> destroyParams;
	for (const EntityId looseEntityId : request.looseEntityIds)
	{
		EntityGraph::SEntityDestroyParams params;
		params.entityId = looseEntityId;
		destroyParams.push_back(params);
	}

	CRY_ASSERT(request.parentEntityId != INVALID_ENTITYID);
	IInventoryApi* pInventoryApi = gEnv->pCIGServices->GetExternal()->GetInventoryApi();
	CFuture<CigOptionalErrorResult<CigError>> destroyFuture = pInventoryApi->AsyncDestroyEntities(destroyParams, "CCargoSystem::DestroyLooseEntities");
	request.deleteFutureHandle = destroyFuture.OnResolved([this, requestId](CigOptionalErrorResult<CigError>&& result)
	{
		SWriteLockedValue<TRemoveEntityClassRequests> removeRequests(m_removeEntityClassRequests);
		TRemoveEntityClassRequests::iterator it = removeRequests->find(requestId);
		if (it == removeRequests->end())
		{
			return;
		}

		if (!result)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncDestroyEntities failed for parent entity id [$$] with the error: $$", it->second.parentEntityId, result.GetError());
			DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::DestroyLooseCargoFailed);
			return;
		}

		DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::Success);
	});
}

uint64 CCargoSystem::AsyncRemoveCargo_DGS(EntityId parentEntityId, std::vector<ICargoSystem::SEntityClassQuantityEntry>&& removedEntityClassEntries, std::vector<EntityId>&& looseCargoEntityIds, const SInventoryId& affectedInventoryId, eastl::vector<EntityId>&& ownerIdAuthorizationList, TRemoveCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const uint64 requestId = ++m_requestId;
	for (const ICargoSystem::SEntityClassQuantityEntry& entry : removedEntityClassEntries)
	{
		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO(
				{ ETraceTag::Cargo },
				"[CargoSystem] [AsyncRemoveResourcesFromCargoGrids_DGS] parentEntityId[$$] entityClassGUID[$$] quantity[$$] legalOwnerId[$$] requestId[$$]",
				parentEntityId,
				entry.entityClassGUID,
				entry.quantity,
				entry.legalOwnerId,
				requestId);
		}
	}

	CRY_ASSERT(gEnv->bServer);
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] should never be invoked on non-authoritative server! Failed for parent id [$$]", "CCargoSystem::AsyncRemoveCargo_DGS", parentEntityId);
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::NonAuthoritative);
		return kInvalidCargoRequestId;
	}

	if (parentEntityId == INVALID_ENTITYID)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] Called with an invalid entity id!", "CCargoSystem::AsyncRemoveCargo_DGS");
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::InvalidParentEntityId);
		return kInvalidCargoRequestId;
	}

	for (const ICargoSystem::SEntityClassQuantityEntry& entry : removedEntityClassEntries)
	{
		const DataCoreRecordRef<SCEntityClass> entityClassRecord(entry.entityClassGUID);
		if (entityClassRecord.GetRootStruct() == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Invalid Resource GUID in request! Failed for parent id [$$] for the resource guid [$$]",
				"CCargoSystem::AsyncRemoveCargo_DGS",
				parentEntityId,
				entry.entityClassGUID);
			CRY_ASSERT(callback);
			callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::ResourceTypeInvalid);
			return kInvalidCargoRequestId;
		}

		if (entry.quantity <= 0)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Invalid Resource quantity in request! Failed for parent id [$$] for the resource guid [$$] with the quantity request of [$$] SCUs",
				"CCargoSystem::AsyncRemoveCargo_DGS",
				parentEntityId,
				entry.entityClassGUID,
				entry.quantity);
			CRY_ASSERT(callback);
			callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::ResourceQuantityInvalid);
			return kInvalidCargoRequestId;
		}
	}

	const uint64 getCargoRequestId = AsyncGetTotalCargoCapacityAndOccupancy(parentEntityId, [this, requestId](uint64 getCargoRequestId, ECargoQueryCapacityResult queryCargoResult, const SCargoAmount&, const SCargoAmount&, const SCargoAmount&, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes, std::vector<SGridCapacityAndOccupancy>&& gridCapacitiesAndOccupancies)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO(
				{ ETraceTag::Cargo },
				"[CargoSystem] [AsyncRemoveResourcesFromCargoGrids_DGS :: AsyncGetCargo_DGS] requestId[$$] queryCargoResult[$$]",
				requestId,
				SerializedMetaDataEnumLookupFromValue(queryCargoResult));
		}

		SWriteLockedValue<TRemoveEntityClassRequests> requests(m_removeEntityClassRequests);
		TRemoveEntityClassRequests::iterator requestIt = requests->find(requestId);
		if (requestIt == requests->end())
		{
			return;
		}

		SRequestRemoveEntityClassData& request = requestIt->second;
		CRY_ASSERT(request.getCargoRequestId == getCargoRequestId);
		request.gridCapacitiesAndOccupancies = std::move(gridCapacitiesAndOccupancies);

		for (const EntityId looseEntityId : request.looseEntityIds)
		{
			const std::vector<EntityGraph::SPersistentEntityData>::const_iterator looseIt = std::find_if(looseContainerNodes.begin(), looseContainerNodes.end(), [looseEntityId](const EntityGraph::SPersistentEntityData& looseNode)
			{
				return looseNode.m_entityId == looseEntityId;
			});

			if (looseIt == looseContainerNodes.end())
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "Failed to find all loose cargo to delete!  VehicleId[$$]", request.parentEntityId);
				DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::LooseCargoNotFound);
				return;
			}
		}

		if (request.entityClassQuantities.empty())
		{
			DestroyLooseEntities(requestId);
			return;
		}

		CigFunction<void(const IEntityClass*)> removeImplFn = [this, requestId](const IEntityClass* pParentClass)
		{
			SWriteLockedValue<TRemoveEntityClassRequests> removeRequests(m_removeEntityClassRequests);
			TRemoveEntityClassRequests::iterator wIt = removeRequests->find(requestId);
			if (wIt == removeRequests->end())
			{
				return;
			}

			SRequestRemoveEntityClassData& removeRequest = wIt->second;
			CRY_ASSERT(wIt->second.unpackingPlan.repackingPlan.initState == ContainerPacking::SPackingPlan::EInitializationState::Uninitialized);

			const ECargoPackingResult initResult = CargoPacking::InitializePackingPlanFromGridAndOccupancyVec(removeRequest.parentEntityId, pParentClass, removeRequest.gridCapacitiesAndOccupancies, removeRequest.unpackingPlan.repackingPlan);
			if (initResult != ECargoPackingResult::Success)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] GenerateCargoUnpackingPlan failed with the result [$$] requestId[$$]", "CCargoSystem::AsyncRemoveCargo_DGS", SerializedMetaDataEnumLookupFromValue(initResult), requestId);
				DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::PackingFailed);
				return;
			}

			ContainerPacking::SUnpackingPlan& rUnpackingPlan = removeRequest.unpackingPlan;
			CargoPacking::SortUnpackingPlanContainersItems(rUnpackingPlan);
			CRY_ASSERT(rUnpackingPlan.repackingPlan.initState == ContainerPacking::SPackingPlan::EInitializationState::Initialized);

			std::vector<ContainerPacking::SContainer*, TempAllocator<ContainerPacking::SContainer*>> sortedCargoGrids;
			for (ContainerPacking::SContainer& rContainer : rUnpackingPlan.repackingPlan.containers)
			{
				sortedCargoGrids.push_back(&rContainer);
			}

			for (ICargoSystem::SEntityClassQuantityEntry& classEntry : removeRequest.entityClassQuantities)
			{
				for (ContainerPacking::SContainer* pContainer : sortedCargoGrids)
				{
					if (classEntry.quantity <= 0)
					{
						break;
					}

					if (!removeRequest.affectedInventoryId.IsValid() || removeRequest.affectedInventoryId.GetEntityId() == pContainer->containerId)
					{
						for (ContainerPacking::SItem& rItem : pContainer->items)
						{
							if (classEntry.quantity <= 0)
							{
								break;
							}

							if (rItem.creationRequest.quantity != 0 || rItem.pEntityClass == nullptr)
							{
								continue;
							}

							if (rItem.pEntityClass->GetClassGUID() != classEntry.entityClassGUID)
							{
								continue;
							}

							rItem.creationRequest.quantity = ContainerPacking::SUnpackingPlan::kMarkedUnpacked;
							--classEntry.quantity;
						}
					}
				}

				if (classEntry.quantity != 0)
				{
					const IEntityClass* pMissingClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(classEntry.entityClassGUID);
					IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(removeRequest.parentEntityId);
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"[CCargoSystem::AsyncRemoveCargo_DGS] Not enough resources[$$] found on entity[$$]. RequestId[$$]",
						pMissingClass != nullptr ? pMissingClass->GetName() : "UNKNOWN",
						pParentEntity ? pParentEntity->GetName() : "UNKNOWN",
						requestId);
					DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::InsufficientCargo);
					return;
				}
			}

			const ECargoPackingResult unpackResult = CargoPacking::GenerateCargoUnpackingPlan(rUnpackingPlan);
			if (unpackResult != ECargoPackingResult::Success)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] GenerateCargoUnpackingPlan failed with the result [$$] requestId[$$]", "CCargoSystem::AsyncRemoveCargo_DGS", SerializedMetaDataEnumLookupFromValue(unpackResult), requestId);
				DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::PackingFailed);
				return;
			}

			VectorMap<SInventoryId, std::vector<SDeleteItemRequestParams>> deletionRequests;
			for (const ContainerPacking::SUnpackingPlan::SUnpackedContainer& unpackedContainer : rUnpackingPlan.unpackedEntriesByContainer)
			{
				if (unpackedContainer.unpackedEntries.empty())
				{
					continue;
				}

				const std::pair<VectorMap<SInventoryId, std::vector<SDeleteItemRequestParams>>::iterator, bool> insertIt = deletionRequests.insert(std::make_pair(SInventoryId::Container(unpackedContainer.rContainer->containerId), std::vector<SDeleteItemRequestParams>()));
				CRY_ASSERT(insertIt.second);

				for (const ContainerPacking::SItem& rUnpackedEntry : unpackedContainer.unpackedEntries)
				{
					switch (rUnpackedEntry.creationRequest.quantity)
					{
					case ContainerPacking::SUnpackingPlan::kMarkedSplit:
						CRY_ASSERT(false);
						break;
					case ContainerPacking::SUnpackingPlan::kMarkedUnpacked:
						insertIt.first->second.push_back(SDeleteItemRequestParams(rUnpackedEntry.entityId));
						break;
					case ContainerPacking::SUnpackingPlan::kMarkedRepacked:
						removeRequest.repackItems[unpackedContainer.rContainer->containerId].push_back(rUnpackedEntry);
						break;
					default:
						break;
					}
				}
			}

			eastl::vector<CFuture<EInventoryContainerRequestResult>> futures;
			futures.reserve(deletionRequests.size());
			IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
			for (std::pair<SInventoryId, std::vector<SDeleteItemRequestParams>>& deleteItemRequest : deletionRequests)
			{
				CPromise<EInventoryContainerRequestResult> deletePromise;
				futures.push_back(deletePromise.GetFuture());
				const SInventoryId inventoryId = deleteItemRequest.first;
				AsyncDeleteItems(*pInventoryManager, inventoryId, std::move(deleteItemRequest.second), [deletePromise = std::move(deletePromise), inventoryId](uint64, EInventoryContainerRequestResult deleteResult) mutable
				{
					if (deleteResult != EInventoryContainerRequestResult::Success)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "Failure on deleting entities from inventory[$$]", inventoryId.ToString().c_str());
					}
					else
					{
						CIG_TRACE_INFO({ ETraceTag::Cargo }, "Success on deleting entities from inventory[$$]", inventoryId.ToString().c_str());
					}

					deletePromise.Resolve(deleteResult);
				});
			}

			const bool bIsParentSpawned = static_cast<bool>(gEnv->pEntitySystem->GetEntityPtr(removeRequest.parentEntityId));
			removeRequest.deleteFutureHandle = WhenAll(std::move(futures)).OnResolved([this, requestId, bIsParentSpawned](eastl::vector<EInventoryContainerRequestResult>&& results)
			{
				CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

				EInventoryContainerRequestResult deleteResult = EInventoryContainerRequestResult::Success;
				for (const EInventoryContainerRequestResult result : results)
				{
					if (result != EInventoryContainerRequestResult::Success)
					{
						deleteResult = result;
						break;
					}
				}

				if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
				{
					CIG_TRACE_INFO(
						{ ETraceTag::Cargo },
						"[CargoSystem] [AsyncRemoveResourcesFromCargoGrids_DGS :: AsyncDeleteItems] requestId[$$] deleteResult[$$]",
						requestId,
						SerializedMetaDataEnumLookupFromValue(deleteResult));
				}

				SWriteLockedValue<TRemoveEntityClassRequests> deleteRequests(m_removeEntityClassRequests);
				TRemoveEntityClassRequests::iterator it = deleteRequests->find(requestId);
				if (it == deleteRequests->end())
				{
					return;
				}

				if (deleteResult != EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"AsyncDeleteItemsIf failed for parent entity id [$$] with the error [$$]",
						it->second.parentEntityId,
						SerializedMetaDataEnumLookupFromValue(deleteResult));
					DispatchAndDeleteRequest(requestId, deleteRequests, ECargoRemoveResourcesResult::DeleteItemsFailed);
					return;
				}

				if (it->second.repackItems.empty())
				{
					DestroyLooseEntities(requestId);
					return;
				}

				TRepackItems repackItems = std::move(it->second.repackItems);
				if (bIsParentSpawned)
				{
					RepackUnstowedVehicle_EntityClasses(requestId, std::move(repackItems));
				}
				else
				{
					RepackStowedVehicle_EntityClasses(requestId, std::move(repackItems));
				}
			});
		};

		IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId);
		if (pParentEntity)
		{
			removeImplFn(pParentEntity->GetClass());
			return;
		}

		ICigServices* pExternalServices = gEnv->pCIGServices->GetExternal();
		IInventoryApi* pInventoryApi = pExternalServices != nullptr ? pExternalServices->GetInventoryApi() : nullptr;
		if (pInventoryApi == nullptr)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "No Inventory api, shouldnt be here. Parent entity id [$$].", request.parentEntityId);
			DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::InventoryApiUnavailable);
			return;
		}

		EntityGraph::SEntityGraphQueryFilterParams filterParams;
		filterParams.AddItemType(EItemType::NOITEM_Vehicle, EItemSubType::UNDEFINED);
		std::vector<EntityId, TempAllocator<EntityId>> rootEntityIds;
		rootEntityIds.push_back(request.parentEntityId);

		CFuture<CigResult<EntityGraph::SEntityGraphQueryResult, CigError>> queryFuture = pInventoryApi->AsyncQueryEntities(rootEntityIds, filterParams, "?");
		queryFuture.OnResolved([this, requestId, removeImplFn = std::move(removeImplFn)](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result)
		{
			if (!result || result.GetValue().entities.empty())
			{
				SWriteLockedValue<TRemoveEntityClassRequests> queryRequests(m_removeEntityClassRequests);
				TRemoveEntityClassRequests::iterator it = queryRequests->find(requestId);
				if (it == queryRequests->end())
				{
					return;
				}

				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncQueryEntities failed for parent entity id [$$]", it->second.parentEntityId);
				DispatchAndDeleteRequest(requestId, queryRequests, ECargoRemoveResourcesResult::QueryEntitiesFailed);
				return;
			}

			removeImplFn(result.GetValue().entities.front().entityData.GetClass());
		}).Detach();
	});

	if (getCargoRequestId == kInvalidCargoRequestId)
	{
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::CargoCapacityQueryFailed);
		return kInvalidCargoRequestId;
	}

	SWriteLockedValue<TRemoveEntityClassRequests> requests(m_removeEntityClassRequests);
	SRequestRemoveEntityClassData newRequest;
	newRequest.parentEntityId = parentEntityId;
	newRequest.entityClassQuantities = std::move(removedEntityClassEntries);
	newRequest.affectedInventoryId = affectedInventoryId;
	newRequest.looseEntityIds = std::move(looseCargoEntityIds);
	newRequest.callback = std::move(callback);
	newRequest.getCargoRequestId = getCargoRequestId;
	requests->insert(std::make_pair(requestId, std::move(newRequest)));
	return requestId;
}

uint64 CCargoSystem::AsyncRemoveCargo_DGS(EntityId parentEntityId, std::vector<EntityId>&& removedEntityIdEntries, TRemoveCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	if (removedEntityIdEntries.empty())
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] had no entitys to remove! Failed for parent id [$$]", "CCargoSystem::AsyncRemoveCargo_DGS", parentEntityId);
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::NoEntriesToRemove);
		return kInvalidCargoRequestId;
	}

	const uint64 requestId = ++m_requestId;
	for (const EntityId removedEntityId : removedEntityIdEntries)
	{
		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO(
				{ ETraceTag::Cargo },
				"[CargoSystem] [AsyncRemoveCargo_DGS] parentEntityId[$$] entityClassGUID[$$] quantity[$$] legalOwnerId[$$] requestId[$$]",
				parentEntityId,
				removedEntityId,
				1,
				INVALID_ENTITYID,
				requestId);
		}
	}

	CRY_ASSERT(gEnv->bServer);
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] should never be invoked on non-authoritative server! Failed for parent id [$$]", "CCargoSystem::AsyncRemoveCargo_DGS", parentEntityId);
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::NonAuthoritative);
		return kInvalidCargoRequestId;
	}

	if (parentEntityId == INVALID_ENTITYID)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] Called with an invalid entity id!", "CCargoSystem::AsyncRemoveCargo_DGS");
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::InvalidParentEntityId);
		return kInvalidCargoRequestId;
	}

	for (const EntityId removedEntityId : removedEntityIdEntries)
	{
		if (removedEntityId != INVALID_ENTITYID)
		{
			continue;
		}

		CIG_TRACE_ERROR(
			{ ETraceTag::Cargo },
			"[$$] Invalid entity ID in request! Failed for parent id [$$] for the entity id [$$]",
			"CCargoSystem::AsyncRemoveCargo_DGS",
			parentEntityId,
			removedEntityId);
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::ResourceTypeInvalid);
		return kInvalidCargoRequestId;
	}

	const uint64 getCargoRequestId = AsyncGetTotalCargoCapacityAndOccupancy(parentEntityId, [this, requestId](uint64 getCargoRequestId, ECargoQueryCapacityResult queryCargoResult, const SCargoAmount&, const SCargoAmount&, const SCargoAmount&, std::vector<EntityGraph::SPersistentEntityData>&&, std::vector<SGridCapacityAndOccupancy>&& gridCapacitiesAndOccupancies)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO(
				{ ETraceTag::Cargo },
				"[CargoSystem] [AsyncRemoveCargo_DGS :: AsyncGetCargo_DGS] requestId[$$] queryCargoResult[$$]",
				requestId,
				SerializedMetaDataEnumLookupFromValue(queryCargoResult));
		}

		SWriteLockedValue<TRemoveEntityIdRequests> requests(m_removeEntityIdRequests);
		TRemoveEntityIdRequests::iterator requestIt = requests->find(requestId);
		if (requestIt == requests->end())
		{
			return;
		}

		SRequestRemoveEntityIdData& request = requestIt->second;
		CRY_ASSERT(request.getCargoRequestId == getCargoRequestId);
		request.gridCapacitiesAndOccupancies = std::move(gridCapacitiesAndOccupancies);

		CigFunction<void(const IEntityClass*)> removeImplFn = [this, requestId](const IEntityClass* pParentClass)
		{
			SWriteLockedValue<TRemoveEntityIdRequests> removeRequests(m_removeEntityIdRequests);
			TRemoveEntityIdRequests::iterator wIt = removeRequests->find(requestId);
			if (wIt == removeRequests->end())
			{
				return;
			}

			SRequestRemoveEntityIdData& removeRequest = wIt->second;
			CRY_ASSERT(wIt->second.unpackingPlan.repackingPlan.initState == ContainerPacking::SPackingPlan::EInitializationState::Uninitialized);

			const ECargoPackingResult initResult = CargoPacking::InitializePackingPlanFromGridAndOccupancyVec(removeRequest.parentEntityId, pParentClass, removeRequest.gridCapacitiesAndOccupancies, removeRequest.unpackingPlan.repackingPlan);
			if (initResult != ECargoPackingResult::Success)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] GenerateCargoUnpackingPlan failed with the result [$$] requestId[$$]", "CCargoSystem::AsyncRemoveCargo_DGS", SerializedMetaDataEnumLookupFromValue(initResult), requestId);
				DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::PackingFailed);
				return;
			}

			ContainerPacking::SUnpackingPlan& rUnpackingPlan = removeRequest.unpackingPlan;
			CargoPacking::SortUnpackingPlanContainersItems(rUnpackingPlan);
			CRY_ASSERT(rUnpackingPlan.repackingPlan.initState == ContainerPacking::SPackingPlan::EInitializationState::Initialized);

			std::vector<ContainerPacking::SContainer*, TempAllocator<ContainerPacking::SContainer*>> sortedCargoGrids;
			for (ContainerPacking::SContainer& rContainer : rUnpackingPlan.repackingPlan.containers)
			{
				sortedCargoGrids.push_back(&rContainer);
			}

			for (const EntityId removedEntityId : removeRequest.entityIdEntries)
			{
				bool bFound = false;
				for (ContainerPacking::SContainer* pContainer : sortedCargoGrids)
				{
					for (ContainerPacking::SItem& rItem : pContainer->items)
					{
						if (rItem.entityId != removedEntityId)
						{
							continue;
						}

						rItem.creationRequest.quantity = ContainerPacking::SUnpackingPlan::kMarkedUnpacked;
						bFound = true;
						break;
					}

					if (bFound)
					{
						break;
					}
				}

				if (!bFound)
				{
					IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(removeRequest.parentEntityId);
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"[AsyncRemoveCargo_DGS] Failed to find entity[$$] on entity[$$]. RequestId[$$]",
						removedEntityId,
						pParentEntity ? pParentEntity->GetName() : "UNKNOWN",
						requestId);
					DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::InsufficientCargo);
					return;
				}
			}

			const ECargoPackingResult unpackResult = CargoPacking::GenerateCargoUnpackingPlan(rUnpackingPlan);
			if (unpackResult != ECargoPackingResult::Success)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] GenerateCargoUnpackingPlan failed with the result [$$] requestId[$$]", "CCargoSystem::AsyncRemoveCargo_DGS", SerializedMetaDataEnumLookupFromValue(unpackResult), requestId);
				DispatchAndDeleteRequest(requestId, removeRequests, ECargoRemoveResourcesResult::PackingFailed);
				return;
			}

			VectorMap<SInventoryId, std::vector<SDeleteItemRequestParams>> deletionRequests;
			for (const ContainerPacking::SUnpackingPlan::SUnpackedContainer& unpackedContainer : rUnpackingPlan.unpackedEntriesByContainer)
			{
				if (unpackedContainer.unpackedEntries.empty())
				{
					continue;
				}

				const std::pair<VectorMap<SInventoryId, std::vector<SDeleteItemRequestParams>>::iterator, bool> insertIt = deletionRequests.insert(std::make_pair(SInventoryId::Container(unpackedContainer.rContainer->containerId), std::vector<SDeleteItemRequestParams>()));
				CRY_ASSERT(insertIt.second);

				for (const ContainerPacking::SItem& rUnpackedEntry : unpackedContainer.unpackedEntries)
				{
					switch (rUnpackedEntry.creationRequest.quantity)
					{
					case ContainerPacking::SUnpackingPlan::kMarkedSplit:
						CRY_ASSERT(false);
						break;
					case ContainerPacking::SUnpackingPlan::kMarkedUnpacked:
						insertIt.first->second.push_back(SDeleteItemRequestParams(rUnpackedEntry.entityId));
						break;
					case ContainerPacking::SUnpackingPlan::kMarkedRepacked:
						removeRequest.repackItems[unpackedContainer.rContainer->containerId].push_back(rUnpackedEntry);
						break;
					default:
						break;
					}
				}
			}

			eastl::vector<CFuture<EInventoryContainerRequestResult>> futures;
			futures.reserve(deletionRequests.size());
			IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
			for (std::pair<SInventoryId, std::vector<SDeleteItemRequestParams>>& deleteItemRequest : deletionRequests)
			{
				CPromise<EInventoryContainerRequestResult> deletePromise;
				futures.push_back(deletePromise.GetFuture());
				const SInventoryId inventoryId = deleteItemRequest.first;
				AsyncDeleteItems(*pInventoryManager, inventoryId, std::move(deleteItemRequest.second), [deletePromise = std::move(deletePromise), inventoryId](uint64, EInventoryContainerRequestResult deleteResult) mutable
				{
					if (deleteResult != EInventoryContainerRequestResult::Success)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "Failure on deleting entities from inventory[$$]", inventoryId.ToString().c_str());
					}
					else
					{
						CIG_TRACE_INFO({ ETraceTag::Cargo }, "Success on deleting entities from inventory[$$]", inventoryId.ToString().c_str());
					}

					deletePromise.Resolve(deleteResult);
				});
			}

			const bool bIsParentSpawned = static_cast<bool>(gEnv->pEntitySystem->GetEntityPtr(removeRequest.parentEntityId));
			removeRequest.deleteFutureHandle = WhenAll(std::move(futures)).OnResolved([this, requestId, bIsParentSpawned](eastl::vector<EInventoryContainerRequestResult>&& results)
			{
				CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

				EInventoryContainerRequestResult deleteResult = EInventoryContainerRequestResult::Success;
				for (const EInventoryContainerRequestResult result : results)
				{
					if (result != EInventoryContainerRequestResult::Success)
					{
						deleteResult = result;
						break;
					}
				}

				if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
				{
					CIG_TRACE_INFO(
						{ ETraceTag::Cargo },
						"[CargoSystem] [AsyncRemoveCargo_DGS :: AsyncDeleteItems] requestId[$$] deleteResult[$$]",
						requestId,
						SerializedMetaDataEnumLookupFromValue(deleteResult));
				}

				SWriteLockedValue<TRemoveEntityIdRequests> deleteRequests(m_removeEntityIdRequests);
				TRemoveEntityIdRequests::iterator it = deleteRequests->find(requestId);
				if (it == deleteRequests->end())
				{
					return;
				}

				if (deleteResult != EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"AsyncDeleteItemsIf failed for parent entity id [$$] with the error [$$]",
						it->second.parentEntityId,
						SerializedMetaDataEnumLookupFromValue(deleteResult));
					DispatchAndDeleteRequest(requestId, deleteRequests, ECargoRemoveResourcesResult::DeleteItemsFailed);
					return;
				}

				if (it->second.repackItems.empty())
				{
					DispatchAndDeleteRequest(requestId, deleteRequests, ECargoRemoveResourcesResult::Success);
					return;
				}

				TRepackItems repackItems = std::move(it->second.repackItems);
				if (bIsParentSpawned)
				{
					RepackUnstowedVehicle_EntityIds(requestId, std::move(repackItems));
				}
				else
				{
					RepackStowedVehicle_EntityIds(requestId, std::move(repackItems));
				}
			});
		};

		IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId);
		if (pParentEntity)
		{
			removeImplFn(pParentEntity->GetClass());
			return;
		}

		ICigServices* pExternalServices = gEnv->pCIGServices->GetExternal();
		IInventoryApi* pInventoryApi = pExternalServices != nullptr ? pExternalServices->GetInventoryApi() : nullptr;
		if (pInventoryApi == nullptr)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "No Inventory api, shouldnt be here. Parent entity id [$$].", request.parentEntityId);
			DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::InventoryApiUnavailable);
			return;
		}

		EntityGraph::SEntityGraphQueryFilterParams filterParams;
		filterParams.AddItemType(EItemType::NOITEM_Vehicle, EItemSubType::UNDEFINED);
		std::vector<EntityId, TempAllocator<EntityId>> rootEntityIds;
		rootEntityIds.push_back(request.parentEntityId);

		CFuture<CigResult<EntityGraph::SEntityGraphQueryResult, CigError>> queryFuture = pInventoryApi->AsyncQueryEntities(rootEntityIds, filterParams, "?");
		queryFuture.OnResolved([this, requestId, removeImplFn = std::move(removeImplFn)](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result)
		{
			if (!result || result.GetValue().entities.empty())
			{
				SWriteLockedValue<TRemoveEntityIdRequests> queryRequests(m_removeEntityIdRequests);
				TRemoveEntityIdRequests::iterator it = queryRequests->find(requestId);
				if (it == queryRequests->end())
				{
					return;
				}

				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncQueryEntities failed for parent entity id [$$]", it->second.parentEntityId);
				DispatchAndDeleteRequest(requestId, queryRequests, ECargoRemoveResourcesResult::QueryEntitiesFailed);
				return;
			}

			removeImplFn(result.GetValue().entities.front().entityData.GetClass());
		}).Detach();
	});

	if (getCargoRequestId == kInvalidCargoRequestId)
	{
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::CargoCapacityQueryFailed);
		return kInvalidCargoRequestId;
	}

	SWriteLockedValue<TRemoveEntityIdRequests> requests(m_removeEntityIdRequests);
	SRequestRemoveEntityIdData newRequest;
	newRequest.parentEntityId = parentEntityId;
	newRequest.entityIdEntries = std::move(removedEntityIdEntries);
	newRequest.callback = std::move(callback);
	newRequest.getCargoRequestId = getCargoRequestId;
	requests->insert(std::make_pair(requestId, std::move(newRequest)));
	return requestId;
}

uint64 CCargoSystem::AsyncRemoveCargo_DGS(EntityId parentEntityId, std::vector<ICargoSystem::SSellingResourceQuantityEntry>&& removedResources, std::vector<EntityId>&& looseCargoEntityIds, const SInventoryId& affectedInventoryId, eastl::vector<EntityId>&& ownerIdAuthorizationList, TRemoveCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const uint64 requestId = ++m_requestId;
	for (const ICargoSystem::SSellingResourceQuantityEntry& resourceEntry : removedResources)
	{
		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO(
				{ ETraceTag::Cargo },
				"[CargoSystem] [AsyncRemoveResourcesFromCargoGrids_DGS] parentEntityId[$$] resourceClassGUID[$$] quantitySCU[$$] requestId[$$] legalOwnerId[$$]",
				parentEntityId,
				resourceEntry.resourceClassGUID,
				resourceEntry.quantity.GetFractionalStandardCargoUnits(),
				requestId,
				resourceEntry.legalOwnerId);
		}
	}

	CRY_ASSERT(gEnv->bServer);
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] should never be invoked on non-authoritative server! Failed for parent id [$$]", "CCargoSystem::AsyncRemoveCargo_DGS", parentEntityId);
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::NonAuthoritative);
		return kInvalidCargoRequestId;
	}

	if (parentEntityId == INVALID_ENTITYID)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] Called with an invalid entity id!", "CCargoSystem::AsyncRemoveCargo_DGS");
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::InvalidParentEntityId);
		return kInvalidCargoRequestId;
	}

	for (const ICargoSystem::SSellingResourceQuantityEntry& resourceEntry : removedResources)
	{
		const DataCoreRecordRef<SResourceType> resourceType(resourceEntry.resourceClassGUID);
		if (resourceType.GetRootStruct() == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Invalid Resource GUID in request! Failed for parent id [$$] for the resource guid [$$]",
				"CCargoSystem::AsyncRemoveCargo_DGS",
				parentEntityId,
				resourceEntry.resourceClassGUID);
			CRY_ASSERT(callback);
			callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::ResourceTypeInvalid);
			return kInvalidCargoRequestId;
		}

		if (resourceEntry.quantity.GetMicroCargoUnits() <= 0)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Invalid Resource quantity in request! Failed for parent id [$$] for the resource guid [$$] with the quantity request of [$$] SCUs",
				"CCargoSystem::AsyncRemoveCargo_DGS",
				parentEntityId,
				resourceEntry.resourceClassGUID,
				resourceEntry.quantity.GetFractionalStandardCargoUnits());
			CRY_ASSERT(callback);
			callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::ResourceQuantityInvalid);
			return kInvalidCargoRequestId;
		}
	}

	const uint64 getCargoRequestId = AsyncGetTotalCargoCapacityAndOccupancy(parentEntityId, [this, requestId](uint64 getCargoRequestId, ECargoQueryCapacityResult queryCargoResult, const SCargoAmount&, const SCargoAmount&, const SCargoAmount&, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes, std::vector<SGridCapacityAndOccupancy>&& gridCapacitiesAndOccupancies)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO(
				{ ETraceTag::Cargo },
				"[CargoSystem] [AsyncRemoveResourcesFromCargoGrids_DGS :: AsyncGetCargo_DGS] requestId[$$] queryCargoResult[$$]",
				requestId,
				SerializedMetaDataEnumLookupFromValue(queryCargoResult));
		}

		SWriteLockedValue<TRemoveResourcesRequests> requests(m_removeResourcesRequests);
		TRemoveResourcesRequests::iterator requestIt = requests->find(requestId);
		if (requestIt == requests->end())
		{
			return;
		}

		SRequestRemoveResourcesData& request = requestIt->second;
		CRY_ASSERT(request.getCargoRequestId == getCargoRequestId);
		request.gridCapacitiesAndOccupancies = std::move(gridCapacitiesAndOccupancies);

		std::map<CryGUID, std::vector<EntityId>, std::less<CryGUID>, TempAllocator<std::pair<const CryGUID, std::vector<EntityId>>>> containerResourceRequests;
		std::vector<EntityId> resourceContainerIds;
		IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();
		for (const EntityGraph::SPersistentEntityData& looseNode : looseContainerNodes)
		{
			const IEntityClass* pLooseClass = pClassRegistry->FindClass(looseNode.m_entityClassGUID);
			if (pLooseClass == nullptr || !pLooseClass->ContainsComponent(IEntityComponentResourceContainer::GetClassComponentId()))
			{
				continue;
			}

			for (const ICargoSystem::SSellingResourceQuantityEntry& resourceEntry : request.resourceQuantities)
			{
				std::vector<EntityId>& resourceEntityIds = containerResourceRequests[resourceEntry.resourceClassGUID];
				if (std::find(resourceEntityIds.begin(), resourceEntityIds.end(), looseNode.m_entityId) == resourceEntityIds.end())
				{
					resourceEntityIds.push_back(looseNode.m_entityId);
				}
			}

			if (std::find(resourceContainerIds.begin(), resourceContainerIds.end(), looseNode.m_entityId) == resourceContainerIds.end())
			{
				resourceContainerIds.push_back(looseNode.m_entityId);
			}
		}

		for (const EntityId looseEntityId : request.looseEntityIds)
		{
			const std::vector<EntityGraph::SPersistentEntityData>::const_iterator looseIt = std::find_if(looseContainerNodes.begin(), looseContainerNodes.end(), [looseEntityId](const EntityGraph::SPersistentEntityData& looseNode)
			{
				return looseNode.m_entityId == looseEntityId;
			});

			if (looseIt == looseContainerNodes.end())
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "Failed to find all loose cargo to delete!  VehicleId[$$]", request.parentEntityId);
				DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::LooseCargoNotFound);
				return;
			}
		}

		if (request.resourceQuantities.empty())
		{
			DestroyLooseItems(requestId);
			return;
		}

		for (const SGridCapacityAndOccupancy& gridEntry : request.gridCapacitiesAndOccupancies)
		{
			resourceContainerIds.push_back(gridEntry.cargoGridId);
		}

		request.getResourcesRequestId = IEntityComponentResourceContainer::AsyncGetResourceValueMaps_WithCallback(std::move(resourceContainerIds), [this, requestId](SCEvt_ResourceContainerGetResourceValueMapsResponse&& evt)
		{
			CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

			if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
			{
				CIG_TRACE_INFO(
					{ ETraceTag::Cargo },
					"[CargoSystem] [AsyncRemoveCargo_DGS :: AsyncGetResourceValueMaps_WithCallback] requestId[$$] evt.eResultCode[$$]",
					requestId,
					SerializedMetaDataEnumLookupFromValue(evt.eResultCode));
			}

			SWriteLockedValue<TRemoveResourcesRequests> valueMapRequests(m_removeResourcesRequests);
			TRemoveResourcesRequests::iterator wIt = valueMapRequests->find(requestId);
			if (wIt == valueMapRequests->end())
			{
				return;
			}

			SRequestRemoveResourcesData& request = wIt->second;
			CRY_ASSERT(request.getResourcesRequestId == evt.requestId);
			request.getResourcesRequestId = 0;

			if (evt.eResultCode != EResourceContainerResult::Success)
			{
				CIG_TRACE_ERROR(
					{ ETraceTag::Cargo },
					"[$$] IEntityComponentResourceContainer::AsyncGetResourceValueMaps_WithCallback Failed for parent entity id [$$] with the error [$$]",
					"evt.eResultCode != EResourceContainerResult::Success",
					request.parentEntityId,
					SerializedMetaDataEnumLookupFromValue(evt.eResultCode));
				DispatchAndDeleteRequest(requestId, valueMapRequests, ECargoRemoveResourcesResult::GetResourceValueMapsFailed);
				return;
			}

			request.entityResourceMaps = std::move(evt.entityResourceMaps);
			CRY_ASSERT(wIt->second.unpackingPlan.repackingPlan.initState == ContainerPacking::SPackingPlan::EInitializationState::Uninitialized);
			SRequestRemoveResourcesData& removeRequest = request;
			IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(removeRequest.parentEntityId);
			const IEntityClass* pParentClass = pParentEntity ? pParentEntity->GetClass() : nullptr;
			std::vector<ICargoSystem::SSellingResourceQuantityEntry> requestedResources = removeRequest.resourceQuantities;
			const ECargoPackingResult unpackResult = CargoPacking::GenerateUnpackedResourceRequests(removeRequest.parentEntityId, pParentClass, removeRequest.gridCapacitiesAndOccupancies, removeRequest.entityResourceMaps, std::move(requestedResources), removeRequest.unpackingPlan);
			if (unpackResult != ECargoPackingResult::Success)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] GenerateCargoUnpackingPlan failed with the result [$$] requestId[$$]", "CCargoSystem::AsyncRemoveCargo_DGS", SerializedMetaDataEnumLookupFromValue(unpackResult), requestId);
				DispatchAndDeleteRequest(requestId, valueMapRequests, ECargoRemoveResourcesResult::PackingFailed);
				return;
			}

			ContainerPacking::SUnpackingPlan& rUnpackingPlan = removeRequest.unpackingPlan;
			CRY_ASSERT(rUnpackingPlan.repackingPlan.initState == ContainerPacking::SPackingPlan::EInitializationState::Initialized);

			for (const ContainerPacking::SUnpackingPlan::SUnpackedContainer& unpackedContainer : rUnpackingPlan.unpackedEntriesByContainer)
			{
				for (const ContainerPacking::SItem& rUnpackedEntry : unpackedContainer.unpackedEntries)
				{
					if (rUnpackedEntry.creationRequest.quantity == ContainerPacking::SUnpackingPlan::kMarkedRepacked)
					{
						removeRequest.repackItems[unpackedContainer.rContainer->containerId].push_back(rUnpackedEntry);
						continue;
					}

					if (rUnpackedEntry.creationRequest.quantity != ContainerPacking::SUnpackingPlan::kMarkedSplit)
					{
						continue;
					}

					for (const std::pair<SResourceWithQuality<CryGUID>, int64>& resourceValue : rUnpackedEntry.resourceValueMap)
					{
						ICargoSystem::SSellingResourceQuantityEntry splitEntry;
						splitEntry.resourceClassGUID = resourceValue.first.m_resource;
						splitEntry.quantity = SCargoAmount(SMicroCargoUnit(resourceValue.second));
						removeRequest.splitAndRepackedResources.push_back(splitEntry);
					}
				}
			}

			VectorMap<SInventoryId, std::vector<SDeleteItemRequestParams>> deletionRequests;
			CargoPacking::Unpack_CollectDeletionRequests(rUnpackingPlan, CargoPacking::eUMF_All, deletionRequests);

			for (ICargoSystem::SSellingResourceQuantityEntry& origResource : removeRequest.resourceQuantities)
			{
				std::vector<ICargoSystem::SSellingResourceQuantityEntry>::iterator repackIt = removeRequest.splitAndRepackedResources.begin();
				while (repackIt != removeRequest.splitAndRepackedResources.end())
				{
					if (repackIt->resourceClassGUID == origResource.resourceClassGUID
						&& std::find(removeRequest.ownerIdsSellingFrom.begin(), removeRequest.ownerIdsSellingFrom.end(), origResource.legalOwnerId) != removeRequest.ownerIdsSellingFrom.end())
					{
						const SCargoAmount minQuantity = std::min(repackIt->quantity, origResource.quantity);
						repackIt->quantity -= minQuantity;
						origResource.quantity -= minQuantity;
						CRY_ASSERT(repackIt->quantity >= 0 && origResource.quantity >= 0);
						if (repackIt->quantity.GetMicroCargoUnits() == 0)
						{
							repackIt = removeRequest.splitAndRepackedResources.erase(repackIt);
						}
						else
						{
							++repackIt;
						}
						if (origResource.quantity.GetMicroCargoUnits() == 0)
						{
							break;
						}
					}
					else
					{
						++repackIt;
					}
				}
			}

			eastl::vector<CFuture<EInventoryContainerRequestResult>> futures;
			futures.reserve(deletionRequests.size());
			IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
			for (std::pair<SInventoryId, std::vector<SDeleteItemRequestParams>>& deleteItemRequest : deletionRequests)
			{
				CPromise<EInventoryContainerRequestResult> deletePromise;
				futures.push_back(deletePromise.GetFuture());
				const SInventoryId inventoryId = deleteItemRequest.first;
				AsyncDeleteItems(*pInventoryManager, inventoryId, std::move(deleteItemRequest.second), [deletePromise = std::move(deletePromise), inventoryId](uint64, EInventoryContainerRequestResult deleteResult) mutable
				{
					if (deleteResult != EInventoryContainerRequestResult::Success)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "Failure on deleting entities from inventory[$$]", inventoryId.ToString().c_str());
					}
					else
					{
						CIG_TRACE_INFO({ ETraceTag::Cargo }, "Success on deleting entities from inventory[$$]", inventoryId.ToString().c_str());
					}

					deletePromise.Resolve(deleteResult);
				});
			}

			const bool bIsParentSpawned = static_cast<bool>(pParentEntity);
			removeRequest.deleteFutureHandle = WhenAll(std::move(futures)).OnResolved([this, requestId, bIsParentSpawned](eastl::vector<EInventoryContainerRequestResult>&& results)
			{
				CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

				EInventoryContainerRequestResult deleteResult = EInventoryContainerRequestResult::Success;
				for (const EInventoryContainerRequestResult result : results)
				{
					if (result != EInventoryContainerRequestResult::Success)
					{
						deleteResult = result;
						break;
					}
				}

				if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
				{
					CIG_TRACE_INFO(
						{ ETraceTag::Cargo },
						"[CargoSystem] [AsyncRemoveResourcesFromCargoGrids_DGS :: AsyncDeleteItems] requestId[$$] deleteResult[$$]",
						requestId,
						SerializedMetaDataEnumLookupFromValue(deleteResult));
				}

				SWriteLockedValue<TRemoveResourcesRequests> deleteRequests(m_removeResourcesRequests);
				TRemoveResourcesRequests::iterator it = deleteRequests->find(requestId);
				if (it == deleteRequests->end())
				{
					return;
				}

				if (deleteResult != EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"AsyncDeleteItemsIf failed for parent entity id [$$] with the error [$$]",
						it->second.parentEntityId,
						SerializedMetaDataEnumLookupFromValue(deleteResult));
					DispatchAndDeleteRequest(requestId, deleteRequests, ECargoRemoveResourcesResult::DeleteItemsFailed);
					return;
				}

				if (it->second.repackItems.empty())
				{
					RepackResources(requestId, true);
					return;
				}

				TRepackItems repackItems = std::move(it->second.repackItems);
				if (bIsParentSpawned)
				{
					RepackUnstowedVehicle_Resources(requestId, std::move(repackItems));
				}
				else
				{
					RepackStowedVehicle_Resources(requestId, std::move(repackItems));
				}
			});
		});
	});

	if (getCargoRequestId == kInvalidCargoRequestId)
	{
		CRY_ASSERT(callback);
		callback(kInvalidCargoRequestId, ECargoRemoveResourcesResult::CargoCapacityQueryFailed);
		return kInvalidCargoRequestId;
	}

	SWriteLockedValue<TRemoveResourcesRequests> requests(m_removeResourcesRequests);
	SRequestRemoveResourcesData newRequest;
	newRequest.parentEntityId = parentEntityId;
	newRequest.resourceQuantities = std::move(removedResources);
	newRequest.affectedInventoryId = affectedInventoryId;
	newRequest.looseEntityIds = std::move(looseCargoEntityIds);
	newRequest.callback = std::move(callback);
	newRequest.getCargoRequestId = getCargoRequestId;
	requests->insert(std::make_pair(requestId, std::move(newRequest)));
	return requestId;
}

void CCargoSystem::RepackUnstowedVehicle_Resources(uint64 requestId, TRepackItems&& repackItems)
{
	SWriteLockedValue<TRemoveResourcesRequests> requests(m_removeResourcesRequests);
	TRemoveResourcesRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveResourcesData& request = requestIt->second;
	IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId);
	if (!pParentEntity)
	{
		CIG_TRACE_WARNING({ ETraceTag::Cargo }, "failed to find unstowed parent entity id [$$]. Maybe use stowed call.", request.parentEntityId);
		RepackResources(requestId, true);
		return;
	}

	IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
	std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> pendingEntries;
	for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : repackItems)
	{
		for (const ContainerPacking::SItem& rItem : repackEntry.second)
		{
			IEntityPtr pItemEntity = gEnv->pEntitySystem->GetEntityPtr(rItem.entityId);
			if (!pInventoryManager->DetachEntityFromOpenInventoryContainer(repackEntry.first, pItemEntity, false))
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "failed to detach from parent id [$$] item id [$$]", repackEntry.first, rItem.entityId);
				continue;
			}

			pendingEntries.push_back(rItem);
		}
	}

	std::vector<SGridCapacityAndOccupancy> gridData;
	for (const SGridCapacityAndOccupancy& gridEntry : request.gridCapacitiesAndOccupancies)
	{
		SGridCapacityAndOccupancy emptyGridEntry = gridEntry;
		emptyGridEntry.capacity = gridEntry.capacity;
		emptyGridEntry.occupancy_Raw = SCargoAmount();
		emptyGridEntry.occupancy_Effective = SCargoAmount();
		gridData.push_back(emptyGridEntry);
	}

	ContainerPacking::SPackingPlan packingPlan;
	const ECargoPackingResult initResult = CargoPacking::InitializePackingPlanFromGridAndOccupancyVec(request.parentEntityId, pParentEntity->GetClass(), gridData, packingPlan);
	if (initResult != ECargoPackingResult::Success)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "InitializePackingPlan failed for parent entity id [$$] with the packing error [$$]", request.parentEntityId, SerializedMetaDataEnumLookupFromValue(initResult));
		DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::PackingFailed);
		return;
	}

	const ECargoPackingResult packingResult = CargoPacking::GenerateCargoPackingPlan(pendingEntries, packingPlan);
	if (packingResult != ECargoPackingResult::Success)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "GenerateCargoPackingPlan failed for parent entity id [$$] with the packing error [$$]", request.parentEntityId, SerializedMetaDataEnumLookupFromValue(packingResult));
		DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::PackingFailed);
		return;
	}

	for (ContainerPacking::SContainer& rContainer : packingPlan.containers)
	{
		rContainer.ForEachPackedEntry([pInventoryManager, &rContainer](ContainerPacking::SItem& rItem)
		{
			const CryStringT<char> rank = InventoryUtils::GenerateRank(rItem.gridBox);
			IEntityPtr pItemEntity = gEnv->pEntitySystem->GetEntityPtr(rItem.entityId);
			if (!pInventoryManager->AttachEntityToOpenInventoryContainer(rContainer.containerId, &rItem, rItem.orientation, rank))
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "failed to attach to parent id [$$] item id [$$]", rContainer.containerId, rItem.entityId);
			}
		});
	}

	RepackResources(requestId, false);
}

void CCargoSystem::RepackStowedVehicle_Resources(uint64 requestId, TRepackItems&& repackItems)
{
	SWriteLockedValue<TRemoveResourcesRequests> requests(m_removeResourcesRequests);
	TRemoveResourcesRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveResourcesData& request = requestIt->second;
	if (gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId))
	{
		CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Parent is unstowed parent entity id [$$]. Use unstowed call.", request.parentEntityId);
		return;
	}

	ICigServices* pExternalServices = gEnv->pCIGServices->GetExternal();
	IInventoryApi* pInventoryApi = pExternalServices != nullptr ? pExternalServices->GetInventoryApi() : nullptr;
	if (pInventoryApi == nullptr)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "No Inventory api, shouldnt be here. Parent entity id [$$].", request.parentEntityId);
		DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::InventoryApiUnavailable);
		return;
	}

	for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : repackItems)
	{
		std::vector<ContainerPacking::SItem>& requestItems = request.repackItems[repackEntry.first];
		requestItems.insert(requestItems.end(), repackEntry.second.begin(), repackEntry.second.end());
	}

	EntityGraph::SEntityGraphQueryFilterParams filterParams;
	filterParams.AddItemType(EItemType::NOITEM_Vehicle, EItemSubType::UNDEFINED);
	std::vector<EntityId, TempAllocator<EntityId>> rootEntityIds;
	rootEntityIds.push_back(request.parentEntityId);

	CFuture<CigResult<EntityGraph::SEntityGraphQueryResult, CigError>> queryFuture = pInventoryApi->AsyncQueryEntities(rootEntityIds, filterParams, "?");
	request.deleteFutureHandle = queryFuture.OnResolved([this, requestId](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result)
	{
		SWriteLockedValue<TRemoveResourcesRequests> queryRequests(m_removeResourcesRequests);
		TRemoveResourcesRequests::iterator it = queryRequests->find(requestId);
		if (it == queryRequests->end())
		{
			return;
		}

		if (!result)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncQueryEntities failed for parent entity id [$$]", it->second.parentEntityId);
			DispatchAndDeleteRequest(requestId, queryRequests, ECargoRemoveResourcesResult::QueryEntitiesFailed);
			return;
		}

		const EntityGraph::SEntityGraphQueryResult& data = result.GetValue();
		CRY_ASSERT(!data.entities.empty());
		const uint32 vehicleClassCRC = data.entities.front().entityData.GetClassCRC();
		IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
		pInventoryManager->AsyncGetPersonalLocationInventoryId(it->second.parentEntityId, [this, requestId, vehicleClassCRC](bool success, SInventoryId locationInventoryId)
		{
			SWriteLockedValue<TRemoveResourcesRequests> locationRequests(m_removeResourcesRequests);
			TRemoveResourcesRequests::iterator wIt = locationRequests->find(requestId);
			if (wIt == locationRequests->end())
			{
				return;
			}

			SRequestRemoveResourcesData& removeRequest = wIt->second;
			if (!success || !locationInventoryId.IsValid())
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncGetPersonalLocationInventoryId failed for parent entity id [$$]", removeRequest.parentEntityId);
				DispatchAndDeleteRequest(requestId, locationRequests, ECargoRemoveResourcesResult::LocationInventoryUnavailable);
				return;
			}

			IInventoryContainerManager* pLocationInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
			for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : removeRequest.repackItems)
			{
				std::vector<EntityId> transferIds;
				for (const ContainerPacking::SItem& rItem : repackEntry.second)
				{
					transferIds.push_back(rItem.entityId);
				}

				const uint64 transferRequestId = pLocationInventoryManager->AsyncTransferEntityAggregates(SInventoryId::Container(repackEntry.first), locationInventoryId, std::move(transferIds), std::vector<CryStringT<char>>(), [this, requestId, locationInventoryId, vehicleClassCRC](uint64 inventoryRequestId, EInventoryContainerRequestResult transferResult)
				{
					SWriteLockedValue<TRemoveResourcesRequests> transferRequests(m_removeResourcesRequests);
					TRemoveResourcesRequests::iterator transferIt = transferRequests->find(requestId);
					if (transferIt == transferRequests->end())
					{
						return;
					}

					SRequestRemoveResourcesData& transferRequest = transferIt->second;
					if (transferResult != EInventoryContainerRequestResult::Success)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates failed transferring to location inv for parent entity id [$$] locationId [$$]", transferRequest.parentEntityId, locationInventoryId);
						DispatchAndDeleteRequest(requestId, transferRequests, ECargoRemoveResourcesResult::TransferFailed);
						return;
					}

					std::vector<uint64>::iterator transferIdIt = std::find(transferRequest.transferRequestIds.begin(), transferRequest.transferRequestIds.end(), inventoryRequestId);
					if (transferIdIt == transferRequest.transferRequestIds.end())
					{
						CIG_TRACE_ERROR(
							{ ETraceTag::Cargo },
							"AsyncTransferEntityAggregates failed to find transfer id for requestfor parent entity id [$$] locationId [$$] inventoryRequestId [$$]",
							transferRequest.parentEntityId,
							locationInventoryId,
							inventoryRequestId);
						return;
					}

					transferRequest.transferRequestIds.erase(transferIdIt);
					if (!transferRequest.transferRequestIds.empty())
					{
						return;
					}

					const IEntityClass* pEntryClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(vehicleClassCRC);
					CRY_ASSERT(pEntryClass);

					ContainerPacking::SPackingPlan packingPlan;
					const ECargoPackingResult initResult = CargoPacking::InitializePackingPlanFromGridAndOccupancyVec(transferRequest.parentEntityId, pEntryClass, transferRequest.gridCapacitiesAndOccupancies, packingPlan);
					if (initResult != ECargoPackingResult::Success)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "InitializePackingPlan failed for parent entity id [$$] with the packing error [$$]", transferRequest.parentEntityId, SerializedMetaDataEnumLookupFromValue(initResult));
						DispatchAndDeleteRequest(requestId, transferRequests, ECargoRemoveResourcesResult::PackingFailed);
						return;
					}

					std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> tmpPendingEntries;
					for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : transferRequest.repackItems)
					{
						tmpPendingEntries.insert(tmpPendingEntries.end(), repackEntry.second.begin(), repackEntry.second.end());
					}

					const ECargoPackingResult packingResult = CargoPacking::GenerateCargoPackingPlan(tmpPendingEntries, packingPlan);
					if (packingResult != ECargoPackingResult::Success)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "GenerateCargoPackingPlan failed for parent entity id [$$] with the packing error [$$]", transferRequest.parentEntityId, SerializedMetaDataEnumLookupFromValue(packingResult));
						DispatchAndDeleteRequest(requestId, transferRequests, ECargoRemoveResourcesResult::PackingFailed);
						return;
					}

					IInventoryContainerManager* pReturnInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
					for (ContainerPacking::SContainer& rContainer : packingPlan.containers)
					{
						std::vector<EntityId> returnIds;
						std::vector<CryStringT<char>> itemRanks;
						rContainer.ForEachPackedEntry([&returnIds, &itemRanks](const ContainerPacking::SItem& rItem)
						{
							returnIds.push_back(rItem.entityId);
							itemRanks.push_back(InventoryUtils::GenerateRank(rItem.gridBox));
						});

						if (returnIds.empty())
						{
							continue;
						}

						const uint64 returnRequestId = pReturnInventoryManager->AsyncTransferEntityAggregates(locationInventoryId, SInventoryId::Container(rContainer.containerId), std::move(returnIds), std::move(itemRanks), [this, requestId, locationInventoryId](uint64 returnInventoryRequestId, EInventoryContainerRequestResult returnResult)
						{
							SWriteLockedValue<TRemoveResourcesRequests> returnRequests(m_removeResourcesRequests);
							TRemoveResourcesRequests::iterator returnIt = returnRequests->find(requestId);
							if (returnIt == returnRequests->end())
							{
								return;
							}

							SRequestRemoveResourcesData& returnRequest = returnIt->second;
							if (returnResult != EInventoryContainerRequestResult::Success)
							{
								CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates failed transferring back to vehicle for parent entity id [$$] locationId [$$]", returnRequest.parentEntityId, locationInventoryId);
							}

							std::vector<uint64>::iterator returnIdIt = std::find(returnRequest.transferRequestIds.begin(), returnRequest.transferRequestIds.end(), returnInventoryRequestId);
							if (returnIdIt == returnRequest.transferRequestIds.end())
							{
								CIG_TRACE_ERROR(
									{ ETraceTag::Cargo },
									"AsyncTransferEntityAggregates returned for a non-tracked request, parent entity id [$$] locationId [$$] request [$$]",
									returnRequest.parentEntityId,
									locationInventoryId,
									returnInventoryRequestId);
								return;
							}

							returnRequest.transferRequestIds.erase(returnIdIt);
							if (returnRequest.transferRequestIds.empty())
							{
								RepackResources(requestId, false);
							}
						});

						if (returnRequestId == kInvalidCargoRequestId)
						{
							CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates call invalid from location to ship, parent entity id [$$] locationId [$$]", transferRequest.parentEntityId, locationInventoryId);
							continue;
						}

						transferRequest.transferRequestIds.push_back(returnRequestId);
					}
				});

				if (transferRequestId == kInvalidCargoRequestId)
				{
					CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates call invalid form ship to location, parent entity id [$$] locationId [$$]", removeRequest.parentEntityId, locationInventoryId);
					break;
				}

				removeRequest.transferRequestIds.push_back(transferRequestId);
			}
		});
	});
}

void CCargoSystem::RepackUnstowedVehicle_EntityClasses(uint64 requestId, TRepackItems&& repackItems)
{
	SWriteLockedValue<TRemoveEntityClassRequests> requests(m_removeEntityClassRequests);
	TRemoveEntityClassRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveEntityClassData& request = requestIt->second;
	IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId);
	if (!pParentEntity)
	{
		CIG_TRACE_WARNING({ ETraceTag::Cargo }, "failed to find unstowed parent entity id [$$]. Maybe use stowed call.", request.parentEntityId);
		RepackResources(requestId, true);
		return;
	}

	IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
	for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : repackItems)
	{
		for (const ContainerPacking::SItem& rItem : repackEntry.second)
		{
			IEntityPtr pItemEntity = gEnv->pEntitySystem->GetEntityPtr(rItem.entityId);
			if (!pInventoryManager->DetachEntityFromOpenInventoryContainer(repackEntry.first, pItemEntity, false))
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "failed to detach from parent id [$$] item id [$$]", repackEntry.first, rItem.entityId);
				break;
			}
		}
	}

	for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : repackItems)
	{
		for (const ContainerPacking::SItem& rItem : repackEntry.second)
		{
			IEntityPtr pItemEntity = gEnv->pEntitySystem->GetEntityPtr(rItem.entityId);
			const CryStringT<char> rank = InventoryUtils::GenerateRank(rItem.gridBox);
			if (!pInventoryManager->AttachEntityToOpenInventoryContainer(repackEntry.first, pItemEntity, rItem.orientation, rank))
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "failed to attach to parent id [$$] item id [$$]", repackEntry.first, rItem.entityId);
			}
		}
	}

	DestroyLooseItems(requestId);
}

void CCargoSystem::RepackStowedVehicle_EntityClasses(uint64 requestId, TRepackItems&& repackItems)
{
	SWriteLockedValue<TRemoveEntityClassRequests> requests(m_removeEntityClassRequests);
	TRemoveEntityClassRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveEntityClassData& request = requestIt->second;
	if (gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId))
	{
		CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Parent is unstowed parent entity id [$$]. Use unstowed call.", request.parentEntityId);
		return;
	}

	ICigServices* pExternalServices = gEnv->pCIGServices->GetExternal();
	IInventoryApi* pInventoryApi = pExternalServices != nullptr ? pExternalServices->GetInventoryApi() : nullptr;
	if (pInventoryApi == nullptr)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "No Inventory api, shouldnt be here. Parent entity id [$$].", request.parentEntityId);
		DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::InventoryApiUnavailable);
		return;
	}

	request.repackItems = std::move(repackItems);

	EntityGraph::SEntityGraphQueryFilterParams filterParams;
	filterParams.AddItemType(EItemType::NOITEM_Vehicle, EItemSubType::UNDEFINED);
	std::vector<EntityId, TempAllocator<EntityId>> rootEntityIds;
	rootEntityIds.push_back(request.parentEntityId);

	CFuture<CigResult<EntityGraph::SEntityGraphQueryResult, CigError>> queryFuture = pInventoryApi->AsyncQueryEntities(rootEntityIds, filterParams, "?");
	queryFuture.OnResolved([this, requestId](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result)
	{
		SWriteLockedValue<TRemoveEntityClassRequests> queryRequests(m_removeEntityClassRequests);
		TRemoveEntityClassRequests::iterator it = queryRequests->find(requestId);
		if (it == queryRequests->end())
		{
			return;
		}

		SRequestRemoveEntityClassData& queryRequest = it->second;
		if (!result)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncQueryEntities failed for parent entity id [$$]", queryRequest.parentEntityId);
			DispatchAndDeleteRequest(requestId, queryRequests, ECargoRemoveResourcesResult::QueryEntitiesFailed);
			return;
		}

		const EntityGraph::SEntityGraphQueryResult& data = result.GetValue();
		CRY_ASSERT(!data.entities.empty());

		const SInventoryId locationInventoryId = data.locationInventoryId;
		if (!locationInventoryId.IsValid())
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncGetPersonalLocationInventoryId failed for parent entity id [$$]", queryRequest.parentEntityId);
			DispatchAndDeleteRequest(requestId, queryRequests, ECargoRemoveResourcesResult::LocationInventoryUnavailable);
			return;
		}

		const uint32 vehicleClassCRC = data.entities.front().entityData.GetClassCRC();
		IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
		for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : queryRequest.repackItems)
		{
			std::vector<EntityId> transferIds;
			std::vector<CryStringT<char>> itemRanks;
			for (const ContainerPacking::SItem& rItem : repackEntry.second)
			{
				transferIds.push_back(rItem.entityId);
				itemRanks.push_back(InventoryUtils::GenerateRank(rItem.gridBox));
			}

			const uint64 transferRequestId = pInventoryManager->AsyncTransferEntityAggregates(SInventoryId::Container(repackEntry.first), locationInventoryId, std::move(transferIds), std::move(itemRanks), [this, requestId, locationInventoryId, vehicleClassCRC](uint64 inventoryRequestId, EInventoryContainerRequestResult transferResult)
			{
				SWriteLockedValue<TRemoveEntityClassRequests> transferRequests(m_removeEntityClassRequests);
				TRemoveEntityClassRequests::iterator transferIt = transferRequests->find(requestId);
				if (transferIt == transferRequests->end())
				{
					return;
				}

				SRequestRemoveEntityClassData& transferRequest = transferIt->second;
				if (transferResult != EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates failed transferring to location inv for parent entity id [$$] locationId [$$]", transferRequest.parentEntityId, locationInventoryId);
					DispatchAndDeleteRequest(requestId, transferRequests, ECargoRemoveResourcesResult::TransferFailed);
					return;
				}

				std::vector<uint64>::iterator transferIdIt = std::find(transferRequest.transferRequestIds.begin(), transferRequest.transferRequestIds.end(), inventoryRequestId);
				if (transferIdIt == transferRequest.transferRequestIds.end())
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"AsyncTransferEntityAggregates failed to find transfer id for requestfor parent entity id [$$] locationId [$$] inventoryRequestId [$$]",
						transferRequest.parentEntityId,
						locationInventoryId,
						inventoryRequestId);
					return;
				}

				transferRequest.transferRequestIds.erase(transferIdIt);
				if (!transferRequest.transferRequestIds.empty())
				{
					return;
				}

				for (ContainerPacking::SContainer& rContainer : transferRequest.unpackingPlan.repackingPlan.containers)
				{
					CRY_ASSERT(rContainer.items.size() >= rContainer.numEntriesBeforePacking);
				}

				IInventoryContainerManager* pReturnInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
				for (ContainerPacking::SContainer& rContainer : transferRequest.unpackingPlan.repackingPlan.containers)
				{
					std::vector<EntityId> returnIds;
					std::vector<CryStringT<char>> returnRanks;
					rContainer.ForEachPackedEntry([&returnIds, &returnRanks](const ContainerPacking::SItem& rItem)
					{
						returnIds.push_back(rItem.entityId);
						returnRanks.push_back(InventoryUtils::GenerateRank(rItem.gridBox));
					});

					if (returnIds.empty())
					{
						continue;
					}

					const uint64 returnRequestId = pReturnInventoryManager->AsyncTransferEntityAggregates(locationInventoryId, SInventoryId::Container(rContainer.containerId), std::move(returnIds), std::move(returnRanks), [this, requestId, locationInventoryId](uint64 returnInventoryRequestId, EInventoryContainerRequestResult returnResult)
					{
						SWriteLockedValue<TRemoveEntityClassRequests> returnRequests(m_removeEntityClassRequests);
						TRemoveEntityClassRequests::iterator returnIt = returnRequests->find(requestId);
						if (returnIt == returnRequests->end())
						{
							return;
						}

						SRequestRemoveEntityClassData& returnRequest = returnIt->second;
						if (returnResult != EInventoryContainerRequestResult::Success)
						{
							CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates failed transferring back to vehicle for parent entity id [$$] locationId [$$]", returnRequest.parentEntityId, locationInventoryId);
						}

						std::vector<uint64>::iterator returnIdIt = std::find(returnRequest.transferRequestIds.begin(), returnRequest.transferRequestIds.end(), returnInventoryRequestId);
						if (returnIdIt == returnRequest.transferRequestIds.end())
						{
							CIG_TRACE_ERROR(
								{ ETraceTag::Cargo },
								"AsyncTransferEntityAggregates returned for a non-tracked request, parent entity id [$$] locationId [$$] request [$$]",
								returnRequest.parentEntityId,
								locationInventoryId,
								returnInventoryRequestId);
							return;
						}

						returnRequest.transferRequestIds.erase(returnIdIt);
						if (returnRequest.transferRequestIds.empty())
						{
							DestroyLooseEntities(requestId);
						}
					});

					if (returnRequestId == kInvalidCargoRequestId)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates call invalid from location to ship, parent entity id [$$] locationId [$$]", transferRequest.parentEntityId, locationInventoryId);
						continue;
					}

					transferRequest.transferRequestIds.push_back(returnRequestId);
				}
			});

			if (transferRequestId == kInvalidCargoRequestId)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates call invalid form ship to location, parent entity id [$$] locationId [$$]", queryRequest.parentEntityId, locationInventoryId);
				break;
			}

			queryRequest.transferRequestIds.push_back(transferRequestId);
		}
	}).Detach();
}

void CCargoSystem::RepackUnstowedVehicle_EntityIds(uint64 requestId, TRepackItems&& repackItems)
{
	SWriteLockedValue<TRemoveEntityIdRequests> requests(m_removeEntityIdRequests);
	TRemoveEntityIdRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveEntityIdData& request = requestIt->second;
	IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId);
	if (!pParentEntity)
	{
		CIG_TRACE_WARNING({ ETraceTag::Cargo }, "failed to find unstowed parent entity id [$$]. Maybe use stowed call.", request.parentEntityId);
		RepackResources(requestId, true);
		return;
	}

	IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
	for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : repackItems)
	{
		for (const ContainerPacking::SItem& rItem : repackEntry.second)
		{
			IEntityPtr pItemEntity = gEnv->pEntitySystem->GetEntityPtr(rItem.entityId);
			if (!pInventoryManager->DetachEntityFromOpenInventoryContainer(repackEntry.first, pItemEntity, false))
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "failed to detach from parent id [$$] item id [$$]", repackEntry.first, rItem.entityId);
				break;
			}
		}
	}

	for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : repackItems)
	{
		for (const ContainerPacking::SItem& rItem : repackEntry.second)
		{
			IEntityPtr pItemEntity = gEnv->pEntitySystem->GetEntityPtr(rItem.entityId);
			const CryStringT<char> rank = InventoryUtils::GenerateRank(rItem.gridBox);
			if (!pInventoryManager->AttachEntityToOpenInventoryContainer(repackEntry.first, pItemEntity, rItem.orientation, rank))
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "failed to attach to parent id [$$] item id [$$]", repackEntry.first, rItem.entityId);
			}
		}
	}

	DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::Success);
}

void CCargoSystem::RepackStowedVehicle_EntityIds(uint64 requestId, TRepackItems&& repackItems)
{
	SWriteLockedValue<TRemoveEntityIdRequests> requests(m_removeEntityIdRequests);
	TRemoveEntityIdRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveEntityIdData& request = requestIt->second;
	if (gEnv->pEntitySystem->GetEntityPtr(request.parentEntityId))
	{
		CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Parent is unstowed parent entity id [$$]. Use unstowed call.", request.parentEntityId);
		return;
	}

	ICigServices* pExternalServices = gEnv->pCIGServices->GetExternal();
	IInventoryApi* pInventoryApi = pExternalServices != nullptr ? pExternalServices->GetInventoryApi() : nullptr;
	if (pInventoryApi == nullptr)
	{
		CIG_TRACE_ERROR({ ETraceTag::Cargo }, "No Inventory api, shouldnt be here. Parent entity id [$$].", request.parentEntityId);
		DispatchAndDeleteRequest(requestId, requests, ECargoRemoveResourcesResult::InventoryApiUnavailable);
		return;
	}

	request.repackItems = std::move(repackItems);

	EntityGraph::SEntityGraphQueryFilterParams filterParams;
	filterParams.AddItemType(EItemType::NOITEM_Vehicle, EItemSubType::UNDEFINED);
	std::vector<EntityId, TempAllocator<EntityId>> rootEntityIds;
	rootEntityIds.push_back(request.parentEntityId);

	CFuture<CigResult<EntityGraph::SEntityGraphQueryResult, CigError>> queryFuture = pInventoryApi->AsyncQueryEntities(rootEntityIds, filterParams, "?");
	queryFuture.OnResolved([this, requestId](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result)
	{
		SWriteLockedValue<TRemoveEntityIdRequests> queryRequests(m_removeEntityIdRequests);
		TRemoveEntityIdRequests::iterator it = queryRequests->find(requestId);
		if (it == queryRequests->end())
		{
			return;
		}

		SRequestRemoveEntityIdData& queryRequest = it->second;
		if (!result)
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncQueryEntities failed for parent entity id [$$]", queryRequest.parentEntityId);
			DispatchAndDeleteRequest(requestId, queryRequests, ECargoRemoveResourcesResult::QueryEntitiesFailed);
			return;
		}

		const EntityGraph::SEntityGraphQueryResult& data = result.GetValue();
		CRY_ASSERT(!data.entities.empty());

		const SInventoryId locationInventoryId = data.locationInventoryId;
		if (!locationInventoryId.IsValid())
		{
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncGetPersonalLocationInventoryId failed for parent entity id [$$]", queryRequest.parentEntityId);
			DispatchAndDeleteRequest(requestId, queryRequests, ECargoRemoveResourcesResult::LocationInventoryUnavailable);
			return;
		}

		IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
		for (const std::pair<EntityId, std::vector<ContainerPacking::SItem>>& repackEntry : queryRequest.repackItems)
		{
			std::vector<EntityId> transferIds;
			std::vector<CryStringT<char>> itemRanks;
			for (const ContainerPacking::SItem& rItem : repackEntry.second)
			{
				transferIds.push_back(rItem.entityId);
				itemRanks.push_back(InventoryUtils::GenerateRank(rItem.gridBox));
			}

			const uint64 transferRequestId = pInventoryManager->AsyncTransferEntityAggregates(SInventoryId::Container(repackEntry.first), locationInventoryId, std::move(transferIds), std::move(itemRanks), [this, requestId, locationInventoryId](uint64 inventoryRequestId, EInventoryContainerRequestResult transferResult)
			{
				SWriteLockedValue<TRemoveEntityIdRequests> transferRequests(m_removeEntityIdRequests);
				TRemoveEntityIdRequests::iterator transferIt = transferRequests->find(requestId);
				if (transferIt == transferRequests->end())
				{
					return;
				}

				SRequestRemoveEntityIdData& transferRequest = transferIt->second;
				if (transferResult != EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates failed transferring to location inv for parent entity id [$$] locationId [$$]", transferRequest.parentEntityId, locationInventoryId);
					DispatchAndDeleteRequest(requestId, transferRequests, ECargoRemoveResourcesResult::TransferFailed);
					return;
				}

				std::vector<uint64>::iterator transferIdIt = std::find(transferRequest.transferRequestIds.begin(), transferRequest.transferRequestIds.end(), inventoryRequestId);
				if (transferIdIt == transferRequest.transferRequestIds.end())
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"AsyncTransferEntityAggregates failed to find transfer id for requestfor parent entity id [$$] locationId [$$] inventoryRequestId [$$]",
						transferRequest.parentEntityId,
						locationInventoryId,
						inventoryRequestId);
					return;
				}

				transferRequest.transferRequestIds.erase(transferIdIt);
				if (!transferRequest.transferRequestIds.empty())
				{
					return;
				}

				for (ContainerPacking::SContainer& rContainer : transferRequest.unpackingPlan.repackingPlan.containers)
				{
					CRY_ASSERT(rContainer.items.size() >= rContainer.numEntriesBeforePacking);
				}

				IInventoryContainerManager* pReturnInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
				for (ContainerPacking::SContainer& rContainer : transferRequest.unpackingPlan.repackingPlan.containers)
				{
					std::vector<EntityId> returnIds;
					std::vector<CryStringT<char>> returnRanks;
					rContainer.ForEachPackedEntry([&returnIds, &returnRanks](const ContainerPacking::SItem& rItem)
					{
						returnIds.push_back(rItem.entityId);
						returnRanks.push_back(InventoryUtils::GenerateRank(rItem.gridBox));
					});

					if (returnIds.empty())
					{
						continue;
					}

					const uint64 returnRequestId = pReturnInventoryManager->AsyncTransferEntityAggregates(locationInventoryId, SInventoryId::Container(rContainer.containerId), std::move(returnIds), std::move(returnRanks), [this, requestId, locationInventoryId](uint64 returnInventoryRequestId, EInventoryContainerRequestResult returnResult)
					{
						SWriteLockedValue<TRemoveEntityIdRequests> returnRequests(m_removeEntityIdRequests);
						TRemoveEntityIdRequests::iterator returnIt = returnRequests->find(requestId);
						if (returnIt == returnRequests->end())
						{
							return;
						}

						SRequestRemoveEntityIdData& returnRequest = returnIt->second;
						if (returnResult != EInventoryContainerRequestResult::Success)
						{
							CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates failed transferring back to vehicle for parent entity id [$$] locationId [$$]", returnRequest.parentEntityId, locationInventoryId);
						}

						std::vector<uint64>::iterator returnIdIt = std::find(returnRequest.transferRequestIds.begin(), returnRequest.transferRequestIds.end(), returnInventoryRequestId);
						if (returnIdIt == returnRequest.transferRequestIds.end())
						{
							CIG_TRACE_ERROR(
								{ ETraceTag::Cargo },
								"AsyncTransferEntityAggregates returned for a non-tracked request, parent entity id [$$] locationId [$$] request [$$]",
								returnRequest.parentEntityId,
								locationInventoryId,
								returnInventoryRequestId);
							return;
						}

						returnRequest.transferRequestIds.erase(returnIdIt);
						if (returnRequest.transferRequestIds.empty())
						{
							DispatchAndDeleteRequest(requestId, returnRequests, ECargoRemoveResourcesResult::Success);
						}
					});

					if (returnRequestId == kInvalidCargoRequestId)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates call invalid from location to ship, parent entity id [$$] locationId [$$]", transferRequest.parentEntityId, locationInventoryId);
						continue;
					}

					transferRequest.transferRequestIds.push_back(returnRequestId);
				}
			});

			if (transferRequestId == kInvalidCargoRequestId)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "AsyncTransferEntityAggregates call invalid form ship to location, parent entity id [$$] locationId [$$]", queryRequest.parentEntityId, locationInventoryId);
				break;
			}

			queryRequest.transferRequestIds.push_back(transferRequestId);
		}
	}).Detach();
}

void CCargoSystem::RepackResources(uint64 requestId, bool bCollectRepackRequests)
{
	SWriteLockedValue<TRemoveResourcesRequests> requests(m_removeResourcesRequests);
	TRemoveResourcesRequests::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	SRequestRemoveResourcesData& request = requestIt->second;
	if (bCollectRepackRequests)
	{
		CargoPacking::TRepackRequests repackRequests;
		CargoPacking::Unpack_CollectRepackMoveRequests(request.unpackingPlan, repackRequests);
		for (const std::pair<const CargoPacking::TRepackContext, CargoPacking::SRepackUpdates>& repackRequest : repackRequests)
		{
			const TEntityResourceMaps::const_iterator resourceMapIt = request.entityResourceMaps.find(repackRequest.first.first);
			CRY_ASSERT_MESSAGE(resourceMapIt != request.entityResourceMaps.end(), "Repacked unstowed non-commodities not yet implemented.");
			if (resourceMapIt == request.entityResourceMaps.end())
			{
				continue;
			}

			for (const SMoveItemRequest& moveRequest : repackRequest.second.moveItemRequests)
			{
				const TEntityResourceMaps::const_iterator itemResourceIt = request.entityResourceMaps.find(moveRequest.itemId);
				if (itemResourceIt == request.entityResourceMaps.end())
				{
					continue;
				}

				for (const std::pair<SResourceWithQuality<CryGUID>, int64>& resourceValue : itemResourceIt->second)
				{
					const std::vector<ICargoSystem::SSellingResourceQuantityEntry>::iterator resourceEntryIt = std::find_if(request.splitAndRepackedResources.begin(), request.splitAndRepackedResources.end(), [&resourceValue](const ICargoSystem::SSellingResourceQuantityEntry& entry)
					{
						return entry.resourceClassGUID == resourceValue.first.m_resource;
					});

					if (resourceEntryIt == request.splitAndRepackedResources.end())
					{
						const CryFixedStringT<37> cryGUIDString = resourceValue.first.m_resource.ToString();
						CIG_TRACE_ERROR(
							{ ETraceTag::Cargo },
							"AsyncRemovesResourcesToCargoGrids_DGS is missing resource entry for the resources [$$] in the parent [$$]",
							cryGUIDString.c_str(),
							request.parentEntityId);
						ICargoSystem::SSellingResourceQuantityEntry newEntry;
						newEntry.resourceClassGUID = resourceValue.first.m_resource;
						newEntry.quantity = SCargoAmount(SMicroCargoUnit(resourceValue.second));
						request.splitAndRepackedResources.push_back(newEntry);
						continue;
					}

					resourceEntryIt->quantity += SCargoAmount(SMicroCargoUnit(resourceValue.second));
				}
			}
		}
	}

	for (const ContainerPacking::SUnpackingPlan::SUnpackedContainer& unpackedContainer : request.unpackingPlan.unpackedEntriesByContainer)
	{
		for (const ContainerPacking::SItem& rUnpackedEntry : unpackedContainer.unpackedEntries)
		{
			CRY_ASSERT(rUnpackedEntry.creationRequest.quantity == ContainerPacking::SUnpackingPlan::kMarkedUnpacked || rUnpackedEntry.creationRequest.quantity == ContainerPacking::SUnpackingPlan::kMarkedSplit || rUnpackedEntry.creationRequest.quantity == ContainerPacking::SUnpackingPlan::kMarkedRepacked);
			if (rUnpackedEntry.creationRequest.quantity != ContainerPacking::SUnpackingPlan::kMarkedSplit)
			{
				continue;
			}

			CRY_ASSERT(rUnpackedEntry.resourceValueMap.size() == 1);
			for (const std::pair<SResourceWithQuality<CryGUID>, int64>& resourceValue : rUnpackedEntry.resourceValueMap)
			{
				const SCargoAmount splitQuantity(SMicroCargoUnit(resourceValue.second));
				const std::vector<ICargoSystem::SSellingResourceQuantityEntry>::iterator resourceEntryIt = std::find_if(request.splitAndRepackedResources.begin(), request.splitAndRepackedResources.end(), [&resourceValue](const ICargoSystem::SSellingResourceQuantityEntry& entry)
				{
					return entry.resourceClassGUID == resourceValue.first.m_resource;
				});

				if (resourceEntryIt == request.splitAndRepackedResources.end())
				{
					continue;
				}

				resourceEntryIt->quantity = splitQuantity;
			}
		}
	}

	if (request.splitAndRepackedResources.empty())
	{
		DestroyLooseItems(requestId);
		return;
	}

	QueueDeferredCallback([this, requestId](int)
	{
		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncRemoveResourcesFromCargoGrids_DGS :: QueueDeferredCallback for splitAndRepack] requestId[$$]", requestId);
		}

		SWriteLockedValue<TRemoveResourcesRequests> deferredRequests(m_removeResourcesRequests);
		TRemoveResourcesRequests::iterator it = deferredRequests->find(requestId);
		if (it == deferredRequests->end())
		{
			return;
		}

		SRequestRemoveResourcesData& deferredRequest = it->second;
		for (const ICargoSystem::SSellingResourceQuantityEntry& splitResource : deferredRequest.splitAndRepackedResources)
		{
			std::vector<ICargoSystem::SResourceQuantityEntry> addedResources;
			ICargoSystem::SResourceQuantityEntry addedEntry;
			addedEntry.resourceInstance.m_resource = splitResource.resourceClassGUID;
			addedEntry.quantity = splitResource.quantity;
			addedResources.push_back(addedEntry);

			const uint64 addSplitResourcesRequestId = AsyncAddResourcesToCargoGrids_DGS(deferredRequest.parentEntityId, splitResource.legalOwnerId, std::move(addedResources), [this, requestId](uint64 addSplitResourcesRequestId, ECargoAddResourcesResult addSplitResourcesResult)
			{
				CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

				if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
				{
					CIG_TRACE_INFO(
						{ ETraceTag::Cargo },
						"[CargoSystem] [AsyncRemoveResourcesFromCargoGrids_DGS :: AsyncAddResourcesToCargoGrids_DGS] requestId[$$] deleteResult[$$]",
						requestId,
						SerializedMetaDataEnumLookupFromValue(addSplitResourcesResult));
				}

				SWriteLockedValue<TRemoveResourcesRequests> addRequests(m_removeResourcesRequests);
				TRemoveResourcesRequests::iterator addIt = addRequests->find(requestId);
				if (addIt == addRequests->end())
				{
					return;
				}

				SRequestRemoveResourcesData& request = addIt->second;
				std::vector<uint64>::iterator _addSplitResourcesRequestIdIt = std::find(request.addSplitResourcesRequestIds.begin(), request.addSplitResourcesRequestIds.end(), addSplitResourcesRequestId);
				CRY_ASSERT(_addSplitResourcesRequestIdIt != request.addSplitResourcesRequestIds.end() || *_addSplitResourcesRequestIdIt == addSplitResourcesRequestId);
				if (_addSplitResourcesRequestIdIt != request.addSplitResourcesRequestIds.end())
				{
					request.addSplitResourcesRequestIds.erase(_addSplitResourcesRequestIdIt);
				}

				if (addSplitResourcesResult != ECargoAddResourcesResult::Success)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"[$$] AsyncAddResourcesToCargoGrids_DGS failed for parent entity id [$$] with the error [$$]",
						"CCargoSystem::RepackResources",
						request.parentEntityId,
						SerializedMetaDataEnumLookupFromValue(addSplitResourcesResult));
					DispatchAndDeleteRequest(requestId, addRequests, ECargoRemoveResourcesResult::RepackFailed);
					return;
				}

				if (request.addSplitResourcesRequestIds.empty())
				{
					DestroyLooseItems(requestId);
				}
			});

			deferredRequest.addSplitResourcesRequestIds.push_back(addSplitResourcesRequestId);
		}
	}, 2);
}

void CCargoSystem::CreatePackingItem(const SInventoryContainerManagerEntry& containerEntry, const Vec3& itemDimensions, ContainerPacking::SItem& outItem)
{
	IEntityClass* pEntityClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(containerEntry.entityClassGUID);
	if (pEntityClass == nullptr)
	{
		return;
	}

	uint8 supportedFaceUpFlags = ContainerPacking::kAllFacesSupported;
	uint32 stackingSupportFlagsPerFace = 0;
	const SCargoGridOccupantProperties* pGridOccupantProperties = InventoryUtils::GetGridOccupantProperties(pEntityClass);
	if (pGridOccupantProperties != nullptr)
	{
		supportedFaceUpFlags = pGridOccupantProperties->GetSupportedFaceUpFlags();
		CRY_ASSERT(supportedFaceUpFlags < (1 << (uint8(ContainerPacking::EPackingFace::NumFaces))));
		stackingSupportFlagsPerFace = pGridOccupantProperties->GetStackingSupportFlagsPerFace();
	}

	const ContainerPacking::EPackingFace upwardFace = ContainerPacking::FindMostUpwardFace(containerEntry.orientation);
	const uint32 maskStride = 2;
	CRY_ASSERT(stackingSupportFlagsPerFace < ((1 << (uint32(ECargoFaceStackingSupport::COUNT))) << (uint32(ContainerPacking::EPackingFace::NumFaces) * maskStride)));

	if (gEnv->pGame->GetItemDefinitionByClass(pEntityClass) == nullptr)
	{
		return;
	}

	const Vec3_tpl<uint64> gridSize = ContainerPacking::ToGridSize(itemDimensions);
	const SGridBox gridBox = SGridBox::FromMinAndSize(containerEntry.gridPosition, gridSize);
	outItem = ContainerPacking::SItem(pEntityClass, containerEntry.itemId, gridBox, containerEntry.orientation, upwardFace, supportedFaceUpFlags, stackingSupportFlagsPerFace);
}

uint64 CCargoSystem::AsyncCreateGridItemsToEntity(EntityId entityId, EntityId legalOwnerId, std::vector<ICargoSystem::SGridItemCreationParams>&& items, TCreateGridItemsCallback&& callback)
{
	return AsyncCreateGridItemsToEntity_Impl(entityId, legalOwnerId, true, std::move(items), std::move(callback));
}

uint64 CCargoSystem::AsyncCreateGridItemsToEntity_Impl(EntityId entityId, EntityId legalOwnerId, bool bValidateCanFit, std::vector<ICargoSystem::SGridItemCreationParams>&& items, TCreateGridItemsCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const uint64 requestId = ++m_requestId;
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_INFO(
			{ ETraceTag::Cargo },
			"[CargoSystem] [AsyncCreateGridItemsToEntity_Impl] entityId[$$] bValidateCanFit[$$] items.size()[$$] requestId[$$]",
			entityId,
			bValidateCanFit,
			items.size(),
			requestId);
	}

	CRY_ASSERT_MESSAGE(false, "Needs reimplementation!");
	if (callback)
	{
		callback(kInvalidCargoRequestId, EInventoryContainerRequestResult::Failure, std::move(items), std::vector<std::vector<EntityId>>());
	}

	return kInvalidCargoRequestId;
}

uint64 CCargoSystem::AsyncDestroyGridItemsFromEntity(EntityId entityId, TGridItemPredicate&& removalPredicate, TDestroyGridItemsCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const uint64 requestId = ++m_requestId;
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncDestroyItemsFromEntity] entityId[$$] requestId[$$]", entityId, requestId);
	}

	SWriteLockedValue<TDeleteRequests> deleteRequests(m_deleteRequests);
	SRequestDeleteData newRequest;
	newRequest.callback = std::move(callback);
	deleteRequests->insert(std::make_pair(requestId, std::move(newRequest)));

	AsyncRetrieveAllInventoryContainersForEntity(entityId, [this, requestId, removalPredicate = std::move(removalPredicate)](TInventoryContainers&& containerNodes)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncDestroyItemsFromEntity - auto getFn] requestId[$$] containerNodes.size()[$$]", requestId, containerNodes.size());
		}

		IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
		for (const std::pair<EntityId, const IEntityClass*>& containerNode : containerNodes)
		{
			TGridItemPredicate predicateCopy = removalPredicate;
			AsyncDeleteItemsIf(*pInventoryManager, SInventoryId::Container(containerNode.first), std::move(predicateCopy), [this, requestId](uint64, EInventoryContainerRequestResult result)
			{
				SWriteLockedValue<TDeleteRequests> requests(m_deleteRequests);
				TDeleteRequests::iterator requestIt = requests->find(requestId);
				if (requestIt == requests->end())
				{
					return;
				}

				if (requestIt->second.callback)
				{
					if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
					{
						CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncDestroyItemsFromEntity - callback] requestId[$$] result[$$]", requestId, SerializedMetaDataEnumLookupFromValue(result));
					}

					requestIt->second.callback(requestId, result);
				}

				DeleteRequest(requestId);
			});
		}
	});

	return requestId;
}

void CCargoSystem::CancelRequest(uint64 requestId)
{
	DeleteRequest(requestId);
}

void CCargoSystem::SendCargoHintToPlayer(EntityId playerId, EHintEventType::Enum type) const
{
	CEntityComponentCargoInterface::SendCargoHintToPlayer(playerId, type);
}

ECargoPackingResult CCargoSystem::InitializeCargoPackingPlan(EntityId parentEntityId, const IEntityClass* pParentClass, const std::vector<SGridCapacityAndOccupancy>& gridData, ContainerPacking::SPackingPlan& packingPlan) const
{
	return CargoPacking::InitializePackingPlanFromGridAndOccupancyVec(parentEntityId, pParentClass, gridData, packingPlan);
}

ECargoPackingResult CCargoSystem::GenerateCargoPackingPlan(std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>>& pendingEntries, ContainerPacking::SPackingPlan& packingPlan) const
{
	return CargoPacking::GenerateCargoPackingPlan(pendingEntries, packingPlan);
}

void CCargoSystem::CancelTotalCapacityAndOccupancyRequest(uint64 requestId)
{
	uint64 getCargoRequest = kInvalidCargoRequestId;
	{
		SWriteLockedValue<TTotalCapacityRequests> requests(m_totalCapacityAndOccupancyRequests);
		TTotalCapacityRequests::iterator requestIt = requests->find(requestId);
		if (requestIt != requests->end())
		{
			getCargoRequest = requestIt->second.getCargoRequest;
			requests->erase(requestIt);
		}
	}

	if (getCargoRequest != kInvalidCargoRequestId)
	{
		DeleteRequest(getCargoRequest);
	}
}

void CCargoSystem::CancelAddResourcesRequest(uint64 requestId)
{
	uint64 capacityAndOccupancyRequest = kInvalidCargoRequestId;
	std::vector<uint64> createCargoItemRequests;
	{
		SWriteLockedValue<TAddResourcesRequests> requests(m_addResourcesRequests);
		TAddResourcesRequests::iterator requestIt = requests->find(requestId);
		if (requestIt == requests->end())
		{
			return;
		}

		capacityAndOccupancyRequest = requestIt->second.capacityAndOccupancyRequest;
		createCargoItemRequests = std::move(requestIt->second.createCargoItemRequests);
		requests->erase(requestIt);
	}

	if (capacityAndOccupancyRequest != kInvalidCargoRequestId)
	{
		CancelTotalCapacityAndOccupancyRequest(capacityAndOccupancyRequest);
	}

	for (const uint64 cargoRequestId : createCargoItemRequests)
	{
		CRY_ASSERT(cargoRequestId != kInvalidCargoRequestId);
		DeleteRequest(cargoRequestId);
	}
}

void CCargoSystem::DeleteRequest(uint64 requestId)
{
	{
		SWriteLockedValue<TGetRequests> getRequests(m_getRequests);
		TGetRequests::iterator getIt = getRequests->find(requestId);
		if (getIt != getRequests->end())
		{
			getRequests->erase(getIt);
			return;
		}
	}

	{
		SWriteLockedValue<TGetClientRequests> clientRequests(m_getRequestsClient);
		TGetClientRequests::iterator clientIt = clientRequests->find(requestId);
		if (clientIt != clientRequests->end())
		{
			clientRequests->erase(clientIt);
			return;
		}
	}

	{
		SWriteLockedValue<TCreateRequests> createRequests(m_createRequests);
		TCreateRequests::iterator createIt = createRequests->find(requestId);
		if (createIt != createRequests->end())
		{
			createRequests->erase(createIt);
			return;
		}
	}

	CancelTotalCapacityAndOccupancyRequest(requestId);
	CancelAddResourcesRequest(requestId);
}

void CCargoSystem::QueueDeferredCallback(CigMoveOnlyFunction<void(int)>&& deferredCallback, uint32 frameDelay)
{
	CRY_ASSERT(frameDelay > 0 && frameDelay < 8);
	const int targetFrameId = gEnv->pRenderer->GetFrameID() + static_cast<int>(frameDelay);
	m_callbackQueue.QueueCallback(std::move(deferredCallback), targetFrameId);
}

template<typename TRequestMap, typename... TArgs>
void CCargoSystem::DispatchAndDeleteRequest(uint64 requestId, SWriteLockedValue<TRequestMap>& requests, TArgs... args)
{
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [DispatchAndDeleteRequest] requestId [$$]", requestId);
	}

	typename TRequestMap::iterator requestIt = requests->find(requestId);
	if (requestIt == requests->end())
	{
		return;
	}

	if (requestIt->second.callback)
	{
		requestIt->second.callback(requestId, std::move(args)...);
	}

	requests->erase(requestIt);
}


namespace
{
	void ForEachEntityNodeRecurse(const std::vector<EntityGraph::SEntityNode*>& entities, const CigFunction<void(const EntityGraph::SEntityNode&)>& fn)
	{
		for (EntityGraph::SEntityNode* node : entities)
		{
			CRY_ASSERT(node);
			fn(*node);
			ForEachEntityNodeRecurse(node->attachedEntities, fn);
		}
	}

	void TryAddPotentialInventory(IEntityPtr pEntity, VectorMap<EntityId, const IEntityClass*>& potentialInventories)
	{
		CRY_ASSERT(pEntity != nullptr);
		const IEntityClass* pClass = pEntity->GetClass();
		if (pClass != nullptr)
		{
			if (pClass->ContainsComponent(IInventoryContainerComponent::GetClassComponentId()))
			{
				const SInventoryContainerComponentParams* pParams = pClass->GetComponentParams<SInventoryContainerComponentParams>(IInventoryContainerComponent::GetClassComponentId());
				if (pParams != nullptr && (pParams->GetInventoryType() == EInventoryType::Open || pParams->GetInventoryType() == EInventoryType::OpenAlways))
				{
					potentialInventories.insert(std::make_pair(pEntity->GetId(), pClass));
				}
			}
		}
		else
		{
			CRY_ASSERT(pClass != nullptr);
		}
	}

	void TryAddPotentialInventory(const EntityGraph::SEntityNode& node, VectorMap<EntityId, const IEntityClass*>& potentialInventories)
	{
		const IEntityClass* pClass = node.entityData.GetClass();
		if (pClass != nullptr)
		{
			if (pClass->ContainsComponent(IInventoryContainerComponent::GetClassComponentId()))
			{
				const SInventoryContainerComponentParams* pParams = pClass->GetComponentParams<SInventoryContainerComponentParams>(IInventoryContainerComponent::GetClassComponentId());
				if (pParams != nullptr && (pParams->GetInventoryType() == EInventoryType::Open || pParams->GetInventoryType() == EInventoryType::OpenAlways))
				{
					potentialInventories.insert(std::make_pair(node.entityData.m_entityGEID, node.entityData.GetClass()));
				}
			}
		}
		else
		{
			CRY_ASSERT(pClass != nullptr);
		}
	}

	struct SDefaultContainerData
	{
		struct DefaultContainerEntry
		{
			explicit DefaultContainerEntry(uint32 size)
				: scuSize(size)
			{
			}

			bool IsValid() const
			{
				return hasDefaultContainer && hasResourceContainerParams && containerSizeMatches && isImmutable && hasDefaultComposition && defaultCompositionMatchesResourceType;
			}

			uint32 scuSize = 0;
			const char* defaultContainerEntityClassName = "(unknown)";
			bool hasDefaultContainer = false;
			bool hasResourceContainerParams = false;
			bool containerSizeMatches = false;
			bool isImmutable = false;
			bool hasDefaultComposition = false;
			bool defaultCompositionMatchesResourceType = false;
		};

		SDefaultContainerData()
			: oneSCU(1)
			, twoSCU(2)
			, fourSCU(4)
			, eightSCU(8)
			, sixteenSCU(16)
			, twentyFourSCU(24)
			, thirtyTwoSCU(32)
		{
		}

		const char* resourceTypeRecordName = nullptr;
		DefaultContainerEntry oneSCU;
		DefaultContainerEntry twoSCU;
		DefaultContainerEntry fourSCU;
		DefaultContainerEntry eightSCU;
		DefaultContainerEntry sixteenSCU;
		DefaultContainerEntry twentyFourSCU;
		DefaultContainerEntry thirtyTwoSCU;
	};

	void LogDefaultContainerEntryWarnings(const SDefaultContainerData::DefaultContainerEntry& entry)
	{
		if (!entry.IsValid())
		{
			CryStackStringT<char, 512> warningText;
			warningText.Format("* [%u SCU] Entity Class: %s", entry.scuSize, entry.defaultContainerEntityClassName);
			if (!entry.hasDefaultContainer)
			{
				warningText += "\n  Missing Default Container class!";
			}
			if (!entry.hasResourceContainerParams)
			{
				warningText += "\n  Entity class is missing Resource Container Component Params!";
			}
			if (!entry.containerSizeMatches)
			{
				warningText += "\n  Resource container capacity does not match Resource Type container size mapping!";
			}
			if (!entry.isImmutable)
			{
				warningText += "\n  Resource container is not marked immutable in resource container params!";
			}
			if (!entry.hasDefaultComposition)
			{
				warningText += "\n  Has no default composition!";
			}
			if (!entry.defaultCompositionMatchesResourceType)
			{
				warningText += "\n  Default composition does not match mapped resource type!";
			}
			gEnv->pLog->LogWarning("%s", warningText.c_str());
		}
	}

	bool CreateDefaultContainerEntry(const DataCoreRecordRef<SResourceType>& resourceType, const DataCoreRecordRef<SCEntityClass>& containerEntityClass, SDefaultContainerData::DefaultContainerEntry& containerEntry)
	{
		IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();
		const IEntityClass* pContainerClass = pClassRegistry->FindClass(containerEntityClass.GetGUID());
		if (pContainerClass != nullptr)
		{
			containerEntry.hasDefaultContainer = true;
			containerEntry.defaultContainerEntityClassName = pContainerClass->GetName();

			const SResourceContainerParams* pResourceContainerParams = pContainerClass->GetComponentParams<SResourceContainerParams>(IEntityComponentResourceContainer::GetClassComponentId());
			if (pResourceContainerParams != nullptr)
			{
				const bool isStandardUnit = pResourceContainerParams->capacity && pResourceContainerParams->capacity->GetTypeNameHash() == SStandardCargoUnitData::TypeNameHash();
				containerEntry.containerSizeMatches = isStandardUnit && pResourceContainerParams->capacity->GetCapacityAsSCU() == static_cast<double>(containerEntry.scuSize);
				containerEntry.hasResourceContainerParams = true;
				const EResourceContainerMutabilityLevel mutabilityLevel = pResourceContainerParams->legacyImmutable ? EResourceContainerMutabilityLevel::Immutable : pResourceContainerParams->mutabilityLevel;
				containerEntry.isImmutable = (mutabilityLevel == EResourceContainerMutabilityLevel::Immutable);
				containerEntry.hasDefaultComposition = (pResourceContainerParams->defaultComposition.size() != 0);
				bool compositionMatches = false;
				if (pResourceContainerParams->defaultComposition.size() == 1)
				{
					const SResourceContainerDefaultCompositionEntry& compEntry = pResourceContainerParams->defaultComposition[0];
					if (compEntry.entry.GetRootStruct() != nullptr && compEntry.entry.GetGUID() == resourceType.GetGUID())
					{
						compositionMatches = true;
					}
				}
				containerEntry.defaultCompositionMatchesResourceType = compositionMatches;
			}
		}

		return containerEntry.IsValid();
	}

	void AddGroupResourcesRecursive(const DataCoreRecordRef<SResourceTypeGroup>& groupRef, std::vector<SDefaultContainerData, TempAllocator<SDefaultContainerData>>& containerDataList, std::vector<SDefaultContainerData, TempAllocator<SDefaultContainerData>>& warningContainerDataList)
	{
		const SResourceTypeGroup* pGroup = groupRef.GetRootStruct();
		for (const DataCoreRecordRef<SResourceType>& resourceTypeRef : pGroup->resources)
		{
			const SResourceType* pResourceType = resourceTypeRef.GetRootStruct();
			if (pResourceType != nullptr)
			{
				SDefaultContainerData containerData;
				containerData.resourceTypeRecordName = resourceTypeRef.GetName().c_str();

				bool bAllValid = (pResourceType->defaultCargoContainers != nullptr);
				if (pResourceType->defaultCargoContainers != nullptr)
				{
					if (pResourceType->defaultCargoContainers->oneSCU.GetRootStruct() != nullptr)
					{
						bAllValid &= CreateDefaultContainerEntry(resourceTypeRef, pResourceType->defaultCargoContainers->oneSCU, containerData.oneSCU);
					}
					if (pResourceType->defaultCargoContainers->twoSCU.GetRootStruct() != nullptr)
					{
						bAllValid &= CreateDefaultContainerEntry(resourceTypeRef, pResourceType->defaultCargoContainers->twoSCU, containerData.twoSCU);
					}
					if (pResourceType->defaultCargoContainers->eightSCU.GetRootStruct() != nullptr)
					{
						bAllValid &= CreateDefaultContainerEntry(resourceTypeRef, pResourceType->defaultCargoContainers->eightSCU, containerData.eightSCU);
					}
					if (pResourceType->defaultCargoContainers->sixteenSCU.GetRootStruct() != nullptr)
					{
						bAllValid &= CreateDefaultContainerEntry(resourceTypeRef, pResourceType->defaultCargoContainers->sixteenSCU, containerData.sixteenSCU);
					}
					if (pResourceType->defaultCargoContainers->twentyFourSCU.GetRootStruct() != nullptr)
					{
						bAllValid &= CreateDefaultContainerEntry(resourceTypeRef, pResourceType->defaultCargoContainers->twentyFourSCU, containerData.twentyFourSCU);
					}
					if (pResourceType->defaultCargoContainers->thirtyTwoSCU.GetRootStruct() != nullptr)
					{
						bAllValid &= CreateDefaultContainerEntry(resourceTypeRef, pResourceType->defaultCargoContainers->thirtyTwoSCU, containerData.thirtyTwoSCU);
					}
				}

				if (bAllValid)
				{
					containerDataList.push_back(containerData);
				}
				else if (pResourceType->validateDefaultCargoBox)
				{
					warningContainerDataList.push_back(containerData);
				}
			}
			else
			{
				gEnv->pLog->LogError("[g_cargo.validateDefaultCargoContainers] Null ResourceType record found in group [%s]", groupRef.GetName().c_str());
			}
		}

		for (const DataCoreRecordRef<SResourceTypeGroup>& subGroupRef : pGroup->subGroups)
		{
			if (subGroupRef.GetRootStruct() != nullptr)
			{
				AddGroupResourcesRecursive(subGroupRef, containerDataList, warningContainerDataList);
			}
			else
			{
				gEnv->pLog->LogError("[g_cargo.validateDefaultCargoContainers] Null ResourceTypeGroup record found in group [%s]", groupRef.GetName().c_str());
			}
		}
	}
}

void CCargoSystem::AsyncRetrieveAllInventoryContainersForEntity(EntityId entityId, TInventoryContainersCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncRetrieveAllInventoryContainersForEntity] entityId [$$]", entityId);
	}

	CRY_ASSERT(callback != nullptr);

	const IEntityPtr pParentEntity = gEnv->pEntitySystem->GetEntityPtr(entityId);
	if (pParentEntity)
	{
		TInventoryContainers potentialInventories;
		TryAddPotentialInventory(pParentEntity, potentialInventories);

		const TComponentPtr<IItemPortContainer> pItemPortContainer = pParentEntity->GetComponent<IItemPortContainer>();
		if (pItemPortContainer)
		{
			pItemPortContainer->ForEachItemPort(EPortIterationFlags::Recursive, [&potentialInventories](IItemPort* pPort) -> EPortIteration
			{
				IAttachableComponent* pAttachment = pPort->GetAttachment();
				if (pAttachment != nullptr)
				{
					TryAddPotentialInventory(pAttachment->GetEntityPtr(), potentialInventories);
				}
				return EPortIteration::Continue;
			});
		}

		QueueDeferredCallback([callback = std::move(callback), potentialInventories = std::move(potentialInventories)](int) mutable
		{
			callback(std::move(potentialInventories));
		}, 1u);
	}
	else
	{
		ICIGServicesExternal* pExternal = gEnv->pCIGServices->GetExternal();
		if (pExternal != nullptr)
		{
			IInventoryApi* pInventoryApi = pExternal->GetInventoryApi();
			if (pInventoryApi != nullptr)
			{
				EntityGraph::SEntityGraphQueryFilterParams params;
				params.entityQueryOptionMask |= EntityGraph::eEGQOM_IncludeRoot | EntityGraph::eEGQOM_IncludeChildren;
				params.AddItemType(EItemType::CargoGrid, EItemSubType::All);

				std::vector<EntityId, TempAllocator<EntityId>> queryEntities = { entityId };
				pInventoryApi->AsyncQueryEntities(queryEntities, params).OnResolved([entityId, callback = std::move(callback)](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result) mutable
				{
					CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);
					if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
					{
						CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncRetrieveAllInventoryContainersForEntity - pInventoryAPI->AsyncQueryEntities] entityId [$$] result[$$] response.entities..size()[$$]", entityId, result ? "Success" : "Failure", result ? result.GetValue().entities.size() : 0);
					}

					TInventoryContainers potentialInventories;
					if (!result)
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] Persistent data request failed. Couldn't find the specified entity id. Error: $$", "CCargoSystem::AsyncRetrieveAllInventoryContainersForEntity", result.GetError());
						callback(TInventoryContainers());
						return;
					}

					const EntityGraph::SEntityGraphQueryResult& response = result.GetValue();
					if (response.entities.empty())
					{
						CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[$$] Couldn't find the specified entity [id:$$]", "CCargoSystem::AsyncRetrieveAllInventoryContainersForEntity", cigTraceFld_entityId(entityId));
						callback(TInventoryContainers());
						return;
					}

					CigFunction<void(const EntityGraph::SEntityNode&)> processNode = [&potentialInventories](const EntityGraph::SEntityNode& node)
					{
						TryAddPotentialInventory(node, potentialInventories);
					};

					for (const EntityGraph::SEntityNode& rootNode : response.entities)
					{
						processNode(rootNode);
						for (EntityGraph::SEntityNode* pAttached : rootNode.attachedEntities)
						{
							ForEachEntityNodeRecurse(pAttached->attachedEntities, processNode);
						}
					}

					callback(std::move(potentialInventories));
				}).Detach();
				return;
			}
		}

		callback(TInventoryContainers());
	}
}

void CCargoSystem::AsyncRetrieveAllInventoryContainersAndOcclusionForEntity(EntityId entityId, TInventoryContainersAndOcclusionCallback&& callback)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncRetrieveAllInventoryContainersAndOcclusionForEntity] entityId [$$]", entityId);
	}

	AsyncRetrieveAllInventoryContainersForEntity(entityId, [entityId, callback = std::move(callback)](TInventoryContainers&& containerNodes) mutable
	{
		if (containerNodes.empty())
		{
			callback(std::move(containerNodes), TOcclusionMap());
			return;
		}

		std::vector<EntityId> containerIds;
		for (const std::pair<EntityId, const IEntityClass*>& entry : containerNodes)
		{
			containerIds.push_back(entry.first);
		}

		CRY_ASSERT(containerIds.size() == containerNodes.size());

		IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
		pInventoryManager->AsyncQueryOcclusionDataForOpenInventoryContainer(containerIds, entityId, [entityId, containerNodes = std::move(containerNodes), callback = std::move(callback)](uint64, EInventoryContainerRequestResult occlusionResult, TOcclusionMap&& occlusionsMap) mutable
		{
			CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);
			if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
			{
				CIG_TRACE_INFO({ ETraceTag::Cargo }, "[CargoSystem] [AsyncRetrieveAllInventoryContainersForEntity - AsyncQueryOcclusionDataForOpenInventoryContainer] entityId [$$] occlusionResult[$$] occlusionRanks.size()[$$]", entityId, SerializedMetaDataEnumLookupFromValue(occlusionResult), occlusionsMap.size());
			}

			if (occlusionResult != EInventoryContainerRequestResult::Success)
			{
				CIG_TRACE_ERROR({ ETraceTag::Cargo }, "[AsyncRetrieveAllInventoryContainersAndOcclusionForEntity] failed to query occlusion data for entity [id:$$]", cigTraceFld_entityId(entityId));
				callback(TInventoryContainers(), TOcclusionMap());
				return;
			}

			callback(std::move(containerNodes), std::move(occlusionsMap));
		});
	});
}

const std::vector<SDebugPlayerVehicleInfo>& CCargoSystem::Debug_GetPlayerVehicleListInfo() const
{
	return ms_debugPlayerVehicleListInfo;
}

void CCargoSystem::Debug_SetPlayerVehicleListInfo(EInventoryContainerRequestResult result, const std::vector<SStowContext>& entityData, const std::vector<SDebugVehicleExtraData>& extraData)
{
	ms_bDebugRefresingList = false;
	if (result != EInventoryContainerRequestResult::Success)
	{
		CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Failed to retrieve full debug vehicle list. List maybe be incomplete. [result:$$]", static_cast<int>(result));
	}

	const size_t entityCount = entityData.size();
	const size_t extraDataCount = extraData.size();

	ms_debugPlayerVehicleListInfo.clear();
	ms_debugPlayerVehicleListInfo.reserve(entityCount);

	for (size_t i = 0; i < entityCount; ++i)
	{
		const EntityId vehicleId = entityData[i].entityId;
		ms_debugPlayerVehicleListInfo.emplace_back();
		SDebugPlayerVehicleInfo& info = ms_debugPlayerVehicleListInfo.back();
		info.vehicleId = vehicleId;
		info.vehicleName = entityData[i].pClass->GetName();
		info.bUnstowed = !entityData[i].isStowed;

		const IEntityPtr pShip = gEnv->pEntitySystem->GetEntityPtr(vehicleId);
		if (pShip)
		{
			const TComponentPtr<IVehicle> pVehicle = pShip->GetComponent<IVehicle>();
			if (pVehicle)
			{
				info.vehiclePtr = pVehicle;
			}
		}

		if (entityCount == extraDataCount)
		{
			info.extraData = extraData[i];
		}
	}
}

void CCargoSystem::Debug_ClientRequestAddResources(EntityId vehicleId, uint32 amount, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode, EntityId legalOwnerId)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestAddResources(vehicleId, legalOwnerId, static_cast<int64>(amount), resourceGuid, addMode);
		}
	}
}

void CCargoSystem::Debug_ClientRequestCreateEntities(EntityId vehicleId, std::vector<std::pair<CryGUID, uint32>>&& items, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode, EntityId legalOwnerId)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestCreateEntities(vehicleId, legalOwnerId, std::move(items), resourceGuid, addMode);
		}
	}
}

void CCargoSystem::Debug_ClientRequestRemoveResources(EntityId vehicleId, uint32 amount, const CryGUID& resourceGuid, ECargoDebugRequestMode removeMode, EntityId legalOwnerId)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestRemoveResources(vehicleId, legalOwnerId, static_cast<int64>(amount), resourceGuid, removeMode);
		}
	}
}

void CCargoSystem::Debug_ClientRequestDestroyEntities(EntityId vehicleId, std::vector<std::pair<CryGUID, uint32>>&& items, ECargoDebugRequestMode removeMode)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestDestroyEntities(vehicleId, std::move(items), removeMode);
		}
	}
}

void CCargoSystem::Debug_ClientRequestModifyResourceEntities(EntityId vehicleId, VectorMap<EntityId, std::vector<std::pair<CryGUID, int64>>>&& entityResources)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestModifyResourceEntities(vehicleId, std::move(entityResources));
		}
	}
}

void CCargoSystem::Debug_ClientRefreshPlayerVehicleListInfo(bool bForce)
{
	if (bForce || !ms_bDebugRefresingList)
	{
		ms_bDebugRefresingList = true;
		ms_debugPlayerVehicleListInfo.clear();
		const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
		if (pClientPlayer)
		{
			const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
			if (pCargoDebugHelper)
			{
				pCargoDebugHelper->RequestPlayerVehicleListInfo(bForce);
			}
		}
	}
}

void CCargoSystem::Debug_ClientRefreshEntityResources(EntityId vehicleId, std::vector<std::pair<CryGUID, EntityId>>&& entities, bool bForce)
{
	ms_debugEntityResources.clear();
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestEntityResources(vehicleId, std::move(entities));
		}
	}
}

const CCargoSystem::TEntityResourceMaps& CCargoSystem::Debug_GetEntityResources() const
{
	return ms_debugEntityResources;
}

void CCargoSystem::Debug_SetEntityResources(const TEntityResourceMaps& entityResources)
{
	ms_debugEntityResources = entityResources;
	for (TEntityResourceMaps::iterator it = ms_debugEntityResources.begin(); it != ms_debugEntityResources.end(); ++it)
	{
		IEntity* pEntity = gEnv->pEntitySystem->GetEntity(it->first);
		const IEntityComponentResourceContainerPtr pContainer = pEntity != nullptr ? pEntity->GetComponent<IEntityComponentResourceContainer>() : IEntityComponentResourceContainerPtr();
		if (pContainer)
		{
			pContainer->WithResourceValueMap([&it](const TResourceValueMap& valueMap)
			{
				it->second = valueMap;
			});
		}
	}
}

void CCargoSystem::ValidateDefaultCargoContainers()
{
	if (m_hasValidatedDefaultCargoContainers)
	{
		return;
	}

	m_hasValidatedDefaultCargoContainers = true;
	if (g_pCargoSystemCVars->g_cargo.validateDefaultCargoContainers < 1)
	{
		return;
	}

	std::vector<CryStringT<char>, TempAllocator<CryStringT<char>>> records;
	gEnv->pDataCore->GetRecordNamesForSchema("ResourceTypeDatabase", records);

	if (records.empty())
	{
		gEnv->pLog->LogError("[g_cargo.validateDefaultCargoContainers] No Resource Type Database record found! This may be an inclusions issue?");
		return;
	}

	if (records.size() != 1)
	{
		gEnv->pLog->LogError("[g_cargo.validateDefaultCargoContainers] Multiple Resource Type Databases found, expected one, found [%zu]!?", records.size());
		return;
	}

	const DataCoreRecordRef<SResourceTypeDatabase> resourceTypeDatabase = gEnv->pDataCore->GetRecordByName<SResourceTypeDatabase>(records[0].c_str());
	const SResourceTypeDatabase* pDatabase = resourceTypeDatabase.GetRootStruct();
	if (pDatabase == nullptr)
	{
		gEnv->pLog->LogError("[g_cargo.validateDefaultCargoContainers] Failed to find resource type database params for record name %s", records[0].c_str());
		return;
	}

	std::vector<SDefaultContainerData, TempAllocator<SDefaultContainerData>> containerData;
	std::vector<SDefaultContainerData, TempAllocator<SDefaultContainerData>> warningContainerData;
	containerData.reserve(1024u);
	warningContainerData.reserve(1024u);

	for (const DataCoreRecordRef<SResourceTypeGroup>& groupRef : pDatabase->groups)
	{
		if (groupRef.GetRootStruct() != nullptr)
		{
			AddGroupResourcesRecursive(groupRef, containerData, warningContainerData);
		}
		else
		{
			gEnv->pLog->LogError("[g_cargo.validateDefaultCargoContainers] Null ResourceTypeGroup record found in resourceTypeDatabase record");
		}
	}

	gEnv->pLog->Log("//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////");
	gEnv->pLog->Log("// [g_cargo.validateDefaultCargoContainers] Starting validation dump...");
	gEnv->pLog->Log("\n------------------------------------------------------------------------");
	gEnv->pLog->Log("[g_cargo.validateDefaultCargoContainers] POTENTIAL VALIDATION ERRORS:");
	for (const SDefaultContainerData& warningEntry : warningContainerData)
	{
		gEnv->pLog->LogWarning("!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!");
		gEnv->pLog->LogWarning("ResourceType [%s] errors: please input the correct data or uncheck validateDefaultCargoBox", warningEntry.resourceTypeRecordName);
		LogDefaultContainerEntryWarnings(warningEntry.oneSCU);
		LogDefaultContainerEntryWarnings(warningEntry.twoSCU);
		LogDefaultContainerEntryWarnings(warningEntry.eightSCU);
		LogDefaultContainerEntryWarnings(warningEntry.sixteenSCU);
		LogDefaultContainerEntryWarnings(warningEntry.twentyFourSCU);
		LogDefaultContainerEntryWarnings(warningEntry.thirtyTwoSCU);
	}

	gEnv->pLog->Log("\n------------------------------------------------------------------------");
	gEnv->pLog->Log("[g_cargo.validateDefaultCargoContainers] No issues known:");
	for (const SDefaultContainerData& validEntry : containerData)
	{
		gEnv->pLog->Log("ResourceType [%s]", validEntry.resourceTypeRecordName);
	}

	gEnv->pLog->Log("// [g_cargo.validateDefaultCargoContainers] survey validation completed.");
	gEnv->pLog->Log("//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////");

	if (!warningContainerData.empty())
	{
		CIG_DATA_ASSERT_MESSAGE(warningContainerData.empty(), resourceTypeDatabase.GetName().c_str(), DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), "Potential default cargo container errors found in Resource Type Data Base. See Log for details. If the default cargo container should not be validated, please uncheck validateDefaultCargoBox");
	}
}

void CCargoSystem::Debug_RequestOpenLoadingPlatform(EntityId platform)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestOpenLoadingPlatform(platform);
		}
	}
}

void CCargoSystem::Debug_RequestCloseLoadingPlatform(EntityId platform)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestCloseLoadingPlatform(platform);
		}
	}
}

void CCargoSystem::Debug_RequestSpawnShip(EntityId pManager, const char* vehicleSpawnName, EntityId landingArea, EntityId actorEntity)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const CEntityComponentCargoDebugHelperPtr pCargoDebugHelper = pClientPlayer->GetComponent<CEntityComponentCargoDebugHelper>();
		if (pCargoDebugHelper)
		{
			pCargoDebugHelper->RequestSpawnVehicleInLoadingPlatform(pManager, vehicleSpawnName, landingArea, actorEntity);
		}
	}
}

ECargoPackingResult CContainerPacking::InitializePackingPlan(
	const EntityId parentEntityId,
	const IEntityClass* pParentClass,
	const std::vector<SGridCapacityAndOccupancy>& rGridData,
	ContainerPacking::SPackingPlan& rPackingPlan) const
{
	return CargoPacking::InitializePackingPlanFromGridAndOccupancyVec(
		parentEntityId,
		pParentClass,
		rGridData,
		rPackingPlan,
		CargoPacking::ePIF_GenerateFreeSpaces);
}

ECargoPackingResult CContainerPacking::GeneratePackingPlan(
	std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>>& rPendingEntries,
	ContainerPacking::SPackingPlan& rPackingPlan) const
{
	return CargoPacking::GenerateCargoPackingPlan(rPendingEntries, rPackingPlan);
}
