#include "pch.h"
#include "Core/WarehouseManager.h"

#include "Core/CargoPacking.h"
#include "Core/EntityComponentCargoDebugHelper.h"
#include <CigServices/ICIGServices.h>
#include <CigServices/IEntityDocumentService.h>
#include <CigServices/IInventoryApi.h>
#include <CigServices/IMissionService.h>
#include <CryCore/Events/WarehouseEvents.h>
#include <CryCore/Logging/CigTrace.h>
#include <CryCore/Profiling/CigProfile.h>
#include <CryCore/Serialization/SerializedJson.h>
#include <CryCore/Serialization/SerializedVariable.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/IEntityClass.h>
#include <CryEntitySystem/IEntitySnapshot.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CryGame/IActor.h>
#include <CryGame/IGame.h>
#include <CryGame/IGameFramework.h>
#include <CryGame/ISolarSystem.h>
#include <CryGame/Missions/IMissionSystem.h>
#include <CryGame/Missions/ISCPlayerMissionLog.h>
#include <CrySystem/ITimer.h>
#include <ICIGCargoSystem/CargoSystemUtilities.h>
#include <ICIGCargoSystem/ICIGCargoSystemCVars.h>
#include <ICIGCargoSystem/ICargoSystem.h>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <ICIGCargoSystem/ResourceContainerUtilities.h>
#include <IGameDll/IInventoryContainerManager.h>
#include <IGameDll/InventoryUtils.h>
#include <algorithm>
#include <string>

static const char* const GLOBALCARGOLOADING_PARAMS = "GlobalCargoLoadingData";

IWarehouseManager::TLocationOrdersMap CWarehouseManager::ms_debugWarehouseOrderMap;

CFreeFormVariable<IWarehouseManager::TLocationOrdersMap> g_warehouseOrderFreeFormMap("whmgr.orderMap", IWarehouseManager::TLocationOrdersMap());

void CWarehouseManager::DataCore_PostInitialize()
{
	m_globalLoadingParams = gEnv->pSystem->GetIDataCore()->GetRecordByName<SGlobalCargoLoadingParams>(GLOBALCARGOLOADING_PARAMS);
	if (m_globalLoadingParams.GetData() == nullptr)
	{
		CIG_DATA_ASSERT_MESSAGE(false, "Missing Cargo Loading Param Data", EDevTeam::Design, "Shop is missing Cargo Loading Data Record: - RecordName[%s] ", GLOBALCARGOLOADING_PARAMS);
	}
}

const SGlobalCargoLoadingParams* CWarehouseManager::GetGlobalCargoLoadingParams() const
{
	CRY_ASSERT(m_globalLoadingParams.GetData());
	return m_globalLoadingParams.GetData();
}

float CWarehouseManager::GetLoadingAreaPerSCULoadRateInSeconds() const
{
	const SGlobalCargoLoadingParams* pParams = GetGlobalCargoLoadingParams();
	if (pParams != nullptr)
	{
		return pParams->loadingAreaPerSCULoadRateInSeconds;
	}

	CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Cargo loading params missing, please retore the file or ensure that the cargo loading params is part of the inclusions");
	return 0.0f;
}

float CWarehouseManager::GetCargoBaseLoadRateInSeconds() const
{
	const SGlobalCargoLoadingParams* pParams = GetGlobalCargoLoadingParams();
	if (pParams != nullptr)
	{
		return pParams->baseLoadTimeInSeconds;
	}

	CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Cargo loading params missing, please retore the file or ensure that the cargo loading params is part of the inclusions");
	return 0.0f;
}

float CWarehouseManager::GetCargoBaseUnloadRateInSeconds() const
{
	const SGlobalCargoLoadingParams* pParams = GetGlobalCargoLoadingParams();
	if (pParams != nullptr)
	{
		return pParams->baseUnloadTimeInSeconds;
	}

	CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Cargo loading params missing, please retore the file or ensure that the cargo loading params is part of the inclusions");
	return 0.0f;
}

float CWarehouseManager::GetCargoBoxLoadRateInSeconds(uint8 _boxSize) const
{
	const SGlobalCargoLoadingParams* pParams = GetGlobalCargoLoadingParams();
	if (pParams != nullptr)
	{
		return pParams->boxLoadingTimes.GetAutoLoadingLoadingTime(_boxSize);
	}

	CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Cargo loading params missing, please retore the file or ensure that the cargo loading params is part of the inclusions");
	return 0.0f;
}

float CWarehouseManager::GetCargoBoxUnloadRateInSeconds(uint8 _boxSize) const
{
	const SGlobalCargoLoadingParams* pParams = GetGlobalCargoLoadingParams();
	if (pParams != nullptr)
	{
		return pParams->boxUnloadingTimes.GetAutoLoadingLoadingTime(_boxSize);
	}

	CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Cargo loading params missing, please retore the file or ensure that the cargo loading params is part of the inclusions");
	return 0.0f;
}

uint64 CWarehouseManager::GetTotalCargoBoxLoadRateInSeconds(const std::map<uint8, uint64>& boxQuantities) const
{
	uint64 totalTime = 0;
	for (const std::pair<const uint8, uint64>& entry : boxQuantities)
	{
		totalTime += static_cast<uint64>(static_cast<float>(entry.second) * GetCargoBoxLoadRateInSeconds(entry.first));
	}

	return static_cast<uint64>(static_cast<float>(totalTime) + GetCargoBaseLoadRateInSeconds());
}

uint64 CWarehouseManager::GetTotalCargoBoxUnloadRateInSeconds(const std::map<uint8, uint64>& boxQuantities) const
{
	uint64 totalTime = 0;
	for (const std::pair<const uint8, uint64>& entry : boxQuantities)
	{
		totalTime += static_cast<uint64>(static_cast<float>(entry.second) * GetCargoBoxUnloadRateInSeconds(entry.first));
	}

	return static_cast<uint64>(static_cast<float>(totalTime) + GetCargoBaseUnloadRateInSeconds());
}

float CWarehouseManager::GetCargoBoxLoadRateInSeconds(CryGUID _cargoEntityGuid) const
{
	const IEntityClass* pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(_cargoEntityGuid);
	if (pClass != nullptr)
	{
		return GetCargoBoxLoadRateInSeconds(CargoSystemUtilities::FindBoxSize(pClass));
	}

	CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Order entityGuid missing item class");
	return 0.0f;
}

float CWarehouseManager::GetCargoBoxUnloadRateInSeconds(CryGUID _cargoEntityGuid) const
{
	const IEntityClass* pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(_cargoEntityGuid);
	if (pClass != nullptr)
	{
		return GetCargoBoxUnloadRateInSeconds(CargoSystemUtilities::FindBoxSize(pClass));
	}

	CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Order entityGuid missing item class");
	return 0.0f;
}

CFreeFormVariable<IWarehouseManager::TLocationOrdersMap>& CWarehouseManager::GetOrderFreeFormVariable()
{
	return g_warehouseOrderFreeFormMap;
}

namespace
{
	const char* GetEntityName(const EntityId entityId)
	{
		const IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(entityId);
		if (!pEntity)
		{
			return "UNKNOWN";
		}

		return pEntity->GetName();
	}

	const char* GetLocationName(const uint32& locationId)
	{
		if (gEnv->pGame->GetIGameFramework() == nullptr)
		{
			return "UNKNOWN";
		}

		if (gEnv->pGame->GetIGameFramework()->GetISolarSystem() == nullptr)
		{
			return "UNKNOWN";
		}

		return gEnv->pGame->GetIGameFramework()->GetISolarSystem()->GetLocationName(locationId);
	}

	const char* GetClassName(const CryGUID& classGUID)
	{
		const IEntityClass* pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(classGUID);
		if (pClass != nullptr)
		{
			return pClass->GetName();
		}

		return "UNKNOWN";
	}

	std::string GetMissionName(const EntityId playerId, const CryGUID& missionGuid)
	{
		const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
		if (!pPlayer)
		{
			return "UNKNOWN PLAYER";
		}

		const TComponentPtr<ISCPlayerMissionLog> pMissionLog = pPlayer->GetComponent<ISCPlayerMissionLog>();
		if (!pMissionLog)
		{
			return "UNKNOWN LOG";
		}

		std::string strMission = "UNKNOWN ENTRY";
		pMissionLog->WithMissionEntry(missionGuid, true, [&strMission, pMissionLog](const IMissionEntry& missionEntry)
		{
			const CLocString locInput = pMissionLog->GetMissionTitle(missionEntry.GetDetails(), true, false);
			CLocString locOutput;
			gEnv->pMissionSystem->ProcessExtendedText(locOutput, locInput, missionEntry.GetDetails(), nullptr, nullptr, 0, false, EMissionTextContext::MissionTitle);
			CIG_TRACE_ERROR({ ETraceTag::Cargo }, "Failed to fill mission title information.");
			const CryStringT<wchar_t>& wideTitle = locInput.GetString();
			strMission = std::string(wideTitle.begin(), wideTitle.end());
		});

		return strMission;
	}

	void LogWarehouseOrderDetail(const SWarehouseOrder& order, const char* eventName)
	{
		const IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(order.playerId);
		const IEntityPtr pVehicleEntity = gEnv->pEntitySystem->GetEntityPtr(order.vehicleId);

		CIG_TRACE_EVENT_INFO(
			{ ETraceTag::Cargo },
			eventName,
			"Type[$$], Player $$[$$], Location $$[$$], Vehicle $$[$$], EntityClass $$[$$], mission $$[$$], EntityAmount $$, EntityAmountProcessed $$, PackingEntityProcessed $$, OrderProgress $$, PickupInventoryHolder $$, PersonalInventoryHolder $$, Price $$, BeginTime $$, Duration $$.",
			cigTraceFld_Type(SerializedMetaDataEnumLookupFromValue(order.type)),
			cigTraceFld_EntityName(pPlayerEntity ? pPlayerEntity->GetName() : "Unknown"),
			cigTraceFld_EntityId(order.playerId),
			cigTraceFld_LocationName(GetLocationName(order.locationId)),
			cigTraceFld_LocationId(order.locationId),
			cigTraceFld_EntityName(pVehicleEntity ? pVehicleEntity->GetName() : "Unknown"),
			cigTraceFld_EntityId(order.vehicleId),
			cigTraceFld_Name(GetClassName(order.entityGuid)),
			cigTraceFld_GUID("ClassGUID", order.entityGuid),
			cigTraceFld_Name(GetMissionName(order.playerId, order.missionGUID).c_str()),
			cigTraceFld_MissionId(order.missionGUID.ToString().c_str()),
			cigTraceFld_Int(order.entityCount),
			cigTraceFld_Int(order.numEntitiesProcessed),
			cigTraceFld_Int(order.packingNumEntitiesProcessed),
			cigTraceFld_Text(SerializedMetaDataEnumLookupFromValue(order.orderProgress)),
			cigTraceFld_EntityId(order.pickupInventoryId),
			cigTraceFld_EntityId(order.removalPersonalInventoryId),
			cigTraceFld_Float(static_cast<float>(order.price)),
			cigTraceFld_Time(static_cast<float>(order.beginTimeValue)),
			cigTraceFld_Time(static_cast<float>(order.durationTimeValue)));
	}

	void LogLocationError(EntityId playerId, uint32 locationId, EntityId vehicleId)
	{
		const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
		const IEntityPtr pVehicle = gEnv->pEntitySystem->GetEntityPtr(vehicleId);
		const char* pLocationName = GetLocationName(locationId);

		CIG_TRACE_WARNING(
			{ ETraceTag::Cargo },
			"Warehouse location error: player[$$] playerId[$$] location[$$] locationId[$$]",
			pPlayer ? pPlayer->GetName() : "UNKNOWN",
			cigTraceFld_EntityId(playerId),
			pLocationName,
			cigTraceFld_LocationId(locationId),
			pVehicle ? pVehicle->GetName() : "UNKNOWN",
			cigTraceFld_EntityId(vehicleId));
	}

	void LogVehicleQueryError(const SWarehouseVehicleOrderQuery& query)
	{
		const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(query.playerId);
		const char* pLocationName = GetLocationName(query.locationId);

		CIG_TRACE_WARNING(
			{ ETraceTag::Cargo },
			"Invalid SWarehouseVehicleOrderQuery - Player: $$ [$$], Location: $$ [$$], Vehicles: $$",
			cigTraceFld_Name(pPlayer ? pPlayer->GetName() : "UNKNOWN"),
			cigTraceFld_EntityId(query.playerId),
			cigTraceFld_Name(pLocationName),
			cigTraceFld_LocationId(query.locationId),
			cigTraceFld_UInt(static_cast<uint64>(query.vehicleIds.size())));
	}

	void LogMissionError(EntityId playerId, uint32 locationId, const CryGUID& missionGuid)
	{
		const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
		const char* pLocationName = GetLocationName(locationId);

		CIG_TRACE_WARNING(
			{ ETraceTag::Cargo },
			"Warehouse mission error: player[$$] playerId[$$] location[$$] locationId[$$] missionGuid[$$]",
			pPlayer ? pPlayer->GetName() : "UNKNOWN",
			cigTraceFld_EntityId(playerId),
			pLocationName,
			cigTraceFld_LocationId(locationId),
			cigTraceFld_GUID("MissionId", missionGuid));
	}

	void LogWarehouseDocumentNotice(const EntityId& playerId, const CWarehouseManager::TPlayerOrderEntries& orderEntries)
	{
		const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
		const char* pPlayerName = pPlayer ? pPlayer->GetName() : "UNKNOWN";

		cigFld::ContentList contentList(10);
		for (const std::pair<EntityId, IWarehouseManager::TLocationOrdersMap>& playerEntry : orderEntries)
		{
			const IEntityPtr pDocumentPlayer = gEnv->pEntitySystem->GetEntityPtr(playerEntry.first);
			const char* pDocPlayerName = pDocumentPlayer ? pDocumentPlayer->GetName() : "UNKNOWN";
			contentList.Add("$$[$$]", pDocPlayerName, playerEntry.first);

			for (const std::pair<uint32, VectorMap<EntityId, std::vector<SWarehouseOrder>>>& locationEntry : playerEntry.second)
			{
				const char* pLocationName = GetLocationName(locationEntry.first);
				contentList.Add("-$$[$$]", pLocationName, locationEntry.first);

				for (const std::pair<EntityId, std::vector<SWarehouseOrder>>& vehicleEntry : locationEntry.second)
				{
					const IEntityPtr pVehicle = gEnv->pEntitySystem->GetEntityPtr(vehicleEntry.first);
					const char* pVehicleName = "UNKNOWN";
					if (pVehicle)
					{
						pVehicleName = pVehicle->GetName();
					}
					if (vehicleEntry.first == INVALID_ENTITYID)
					{
						pVehicleName = "NO VEHICLE";
					}
					contentList.Add("--$$[$$]", pVehicleName, vehicleEntry.first);

					for (const SWarehouseOrder& order : vehicleEntry.second)
					{
						CryStringT<char> req;
						if (Serialized::JsonSerialize(order, req))
						{
							contentList.Add("---$$", cigTraceFld_Message(req.c_str()));
						}
					}
				}
			}
		}

		CIG_TRACE_INFO(
			{ ETraceTag::Cargo },
			"Document value for warehouse orders of $$[$$].",
			cigTraceFld_Name(pPlayerName),
			cigTraceFld_EntityId(playerId),
			contentList);
	}
}

void CWarehouseManager::OnEntityEvent(IEntityPtr pEntity, SEntityEvent& event)
{
	if (!gEnv->bServer)
	{
		return;
	}

	CRY_ASSERT(pEntity);
	if (event.event == ENTITY_EVENT_DONE)
	{
		const TComponentPtr<const IActor> pActor = pEntity->GetComponent<const IActor>();
		if (pActor)
		{
			SWriteLockedValue<VectorMap<EntityId, SWarehouseTimerLocation>> playerTimers(m_playerTimers);
			VectorMap<EntityId, SWarehouseTimerLocation>::iterator timerIt = playerTimers->find(pEntity->GetId());
			if (timerIt != playerTimers->end())
			{
				CancelCargoDeckOrders(pEntity->GetId(), true, 0);
				playerTimers->erase(timerIt);
			}
			else
			{
				CIG_TRACE_WARNING({ ETraceTag::Cargo }, "ENTITY_EVENT_DONE called when there are no timers. [$$]", pEntity->GetName());
			}

			gEnv->pEntitySystem->RemoveEntityEventListener(pEntity->GetId(), ENTITY_EVENT_DONE, this);
		}
		else
		{
			CIG_TRACE_WARNING({ ETraceTag::Cargo }, "Received entity event done for non-actor. [$$]", pEntity->GetName());
		}
	}
}

void CWarehouseManager::Update()
{
	UpdateOrderStatuses();
	UpdateTimers();
	UpdateAddOrders();
}

void CWarehouseManager::UpdateTimers()
{
	SWriteLockedValue<VectorMap<EntityId, SWarehouseTimerLocation>> playerTimers(m_playerTimers);
	VectorMap<EntityId, SWarehouseTimerLocation>::iterator timerIt = playerTimers->begin();
	while (timerIt != playerTimers->end())
	{
		if (!timerIt->second.timer.Elapsed())
		{
			++timerIt;
			continue;
		}

		const EntityId playerId = timerIt->first;
		CancelCargoDeckOrders(playerId, false, timerIt->second.locationId);
		timerIt = playerTimers->erase(timerIt);
		gEnv->pEntitySystem->RemoveEntityEventListener(playerId, ENTITY_EVENT_DONE, this);
	}
}

void CWarehouseManager::UpdateAddOrders()
{
	SWriteLockedValue<SWarehouseAddRequests> addRequests(m_addRequests);
	if (!addRequests->orderQueue.empty() && !addRequests->bProcessingAdd)
	{
		SWarehouseAddRequests::SCallbackOrders& currentOrders = addRequests->orderQueue.front();
		CRY_ASSERT(currentOrders.currentOrderIdx <= currentOrders.orders.size());

		if (static_cast<size_t>(currentOrders.currentOrderIdx) == currentOrders.orders.size() || currentOrders.result != EWarehouseOrderResult::Success)
		{
			if (currentOrders.callback)
			{
				currentOrders.callback(currentOrders.result, currentOrders.requestId);
			}
			addRequests->orderQueue.pop_front();
		}
		else
		{
			addRequests->bProcessingAdd = true;
			SWarehouseOrder newOrder = currentOrders.orders[currentOrders.currentOrderIdx];
			AddOrder(std::move(newOrder), [this](EWarehouseOrderResult result, uint64)
			{
				SWriteLockedValue<SWarehouseAddRequests> addRequestsInner(m_addRequests);
				SWarehouseAddRequests::SCallbackOrders& frontOrder = addRequestsInner->orderQueue.front();
				++frontOrder.currentOrderIdx;
				frontOrder.result = result;
				addRequestsInner->bProcessingAdd = false;
			});
		}
	}
}

void CWarehouseManager::UpdateOrderStatuses()
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

	const CTimeValue lastTimestep = gEnv->pTimer->GetLastFrameTime();
	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);

	TPlayerPackingStatuses::iterator it = playerStatuses->begin();
	while (it != playerStatuses->end())
	{
		if (!it->orderStatus.IsAutoOrderStatus())
		{
			const IEntityPtr pVehicle = gEnv->pEntitySystem->GetEntityPtr(it->orderStatus.GetVehicleId());
			if (!pVehicle)
			{
				++it;
				continue;
			}
		}

		const EWarehouseStatusProgress progress = GetPackingStatusProgress(*it);
		if (progress == EWarehouseStatusProgress::kProcessing || progress == EWarehouseStatusProgress::kFinishing)
		{
			TickCurrentStatus(*it, lastTimestep);
		}
		else if (progress == EWarehouseStatusProgress::kFinished)
		{
			FinishProcessingStatus(*it);
			it = playerStatuses->erase(it);
			continue;
		}

		const EWarehouseStatusProgress postProgress = GetPackingStatusProgress(*it);
		if (it->orderStatus.CurrentOrder().orderProgress == EWarehouseOrderProgress::kFinished &&
			postProgress != EWarehouseStatusProgress::kFinishing &&
			postProgress != EWarehouseStatusProgress::kFinished)
		{
			it->orderStatus.initialCurrentPackingCount = 0;
			it->orderStatus.initialCurrentPackingAmount = SMicroCargoUnit(0);
			InitializeNextOrder(*it);
		}

		++it;
	}
}

uint64 CWarehouseManager::AcquireNextRequestId()
{
	SWriteLockedValue<std::vector<uint64>> validIds(m_validRequestIds);
	const uint64 nextId = ++m_requestId;
	validIds->push_back(nextId);
	return m_requestId.load();
}

void CWarehouseManager::CreateGridItems(EntityId parentId, EntityId gridId, EntityId legalOwnerId, const std::vector<ContainerPacking::SItem*>& items, CigFunction<void(bool)>&& cb)
{
	const size_t numCreationRequests = items.size();
	std::vector<SCreateEntityToInventoryRequest, TempAllocator<SCreateEntityToInventoryRequest>> creationRequests;
	creationRequests.reserve(numCreationRequests);

	CCargoSystem::SCreatedItems trackedCreatedItems;
	trackedCreatedItems.containerId = gridId;
	trackedCreatedItems.numCreationRequests = numCreationRequests;

	for (size_t i = 0; i < items.size(); ++i)
	{
		const ContainerPacking::SItem* rPackedEntry = items[i];
		CRY_ASSERT(rPackedEntry);

		TResourceValueMap valueMap;
		if (!GetValueMapForCargoEntryFromDefaultComposition(*rPackedEntry, valueMap, true))
		{
			valueMap = rPackedEntry->resourceValueMap;
		}

		creationRequests.push_back(rPackedEntry->creationRequest);
		SCreateEntityToInventoryRequest& req = creationRequests[i];
		if (!req.pSnapshot)
		{
			req.pSnapshot = gEnv->pEntitySystem->CreateSnapshot();
		}

		const SResourceCrcState crcState(rPackedEntry->resourceValueMap, SResourceValueState::EVersion::INIT);
		req.pSnapshot->Set(RC_SERIALIZED_MAP_NAME, eSVF_Type_Network | eSVF_Type_Persistence | eSVF_Type_LTPBacked, crcState);
	}

	IInventoryContainerManager* pInventoryManager = gEnv->pGame->GetIInventoryContainerManager();
	pInventoryManager->AsyncCreateItems(
		legalOwnerId,
		SInventoryId::Container(gridId),
		eastl::span<const SCreateEntityToInventoryRequest>(creationRequests.data(), creationRequests.size()),
		[parentId, gridId, trackedCreatedItems = std::move(trackedCreatedItems), cb = std::move(cb)](uint64 createGridItemRequestId, EInventoryContainerRequestResult createGridItemResult, std::vector<EntityId>&& createdEntityIds) mutable
		{
			CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

			if (createGridItemResult != EInventoryContainerRequestResult::Success)
			{
				CIG_TRACE_WARNING({ ETraceTag::Cargo }, "CreateGridItems failed! Failed for parent id [$$], for cargoGridId [$$]", parentId, gridId);
				cb(false);
				return;
			}

			if (trackedCreatedItems.numCreationRequests != createdEntityIds.size())
			{
				CIG_TRACE_WARNING({ ETraceTag::Cargo }, "numCreationRequests($$) != createdEntityIds.size($$) Failed for parent id [$$], for cargoGridId [$$]", trackedCreatedItems.numCreationRequests, createdEntityIds.size(), parentId, gridId);
				cb(false);
				return;
			}

			trackedCreatedItems.createdEntityIds = createdEntityIds;

			SResourceContainerBatchInitializeRequest batchInit;
			batchInit.context = __FUNCTION__;
			bool bBatchInitError = false;
			IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();

			for (const CCargoSystem::SCreatedItemValueMaps& rCreatedItemValueMap : trackedCreatedItems.requestedValueMaps)
			{
				const IEntityClass* pEntityClass = pClassRegistry->FindClass(rCreatedItemValueMap.entityClassGUID);
				if (pEntityClass == nullptr)
				{
					CIG_TRACE_WARNING({ ETraceTag::Cargo }, "[$$] Batch init resource containers for parent[$$] found an invalid class GUID [$$]", __FUNCTION__, parentId, rCreatedItemValueMap.entityClassGUID);
					bBatchInitError = true;
					continue;
				}

				const SResourceContainerParams* pResourceContainerParams = pEntityClass->GetComponentParams<SResourceContainerParams>(IEntityComponentResourceContainer::GetClassComponentId());
				if (pResourceContainerParams == nullptr)
				{
					CIG_DATA_ASSERT_MESSAGE(pResourceContainerParams != nullptr, pEntityClass->GetName(), DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), "Cargo container class doesn't have resource container params!");
					bBatchInitError = true;
					continue;
				}

				if (pResourceContainerParams->legacyImmutable || pResourceContainerParams->mutabilityLevel == EResourceContainerMutabilityLevel::Immutable)
				{
					if (pResourceContainerParams->defaultComposition.empty())
					{
						CIG_DATA_ASSERT_MESSAGE(!pResourceContainerParams->defaultComposition.empty(), pEntityClass->GetName(), DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), "Cargo container class is marked immutable but has no default composition!");
					}
					continue;
				}

				if (bBatchInitError)
				{
					continue;
				}

				bool bFoundMatchingInit = false;
				for (SResourceContainerBatchInitializeRequest::SResourceInit& rResourceInits : batchInit.resourceInits)
				{
					CRY_ASSERT(!rResourceInits.valueMap.empty());
					CRY_ASSERT(!rCreatedItemValueMap.resourceValueMap.empty());

					bool bMapsEqual = (rResourceInits.valueMap.size() == rCreatedItemValueMap.resourceValueMap.size());
					if (bMapsEqual)
					{
						for (const std::pair<SResourceWithQuality<CryGUID>, int64>& entry : rResourceInits.valueMap)
						{
							TResourceValueMap::const_iterator findIt = rCreatedItemValueMap.resourceValueMap.find(entry.first);
							if (findIt == rCreatedItemValueMap.resourceValueMap.end() || findIt->second != entry.second)
							{
								bMapsEqual = false;
								break;
							}
						}
					}

					if (bMapsEqual)
					{
						CRY_ASSERT(rCreatedItemValueMap.creationIndex < trackedCreatedItems.createdEntityIds.size());
						rResourceInits.resourceContainerIds.push_back(trackedCreatedItems.createdEntityIds[rCreatedItemValueMap.creationIndex]);
						bFoundMatchingInit = true;
						break;
					}
				}

				if (!bFoundMatchingInit)
				{
					batchInit.resourceInits.emplace_back();
					SResourceContainerBatchInitializeRequest::SResourceInit& newInit = batchInit.resourceInits.back();
					newInit.valueMap = rCreatedItemValueMap.resourceValueMap;
					CRY_ASSERT(rCreatedItemValueMap.creationIndex < trackedCreatedItems.createdEntityIds.size());
					newInit.resourceContainerIds.push_back(trackedCreatedItems.createdEntityIds[rCreatedItemValueMap.creationIndex]);
				}
			}

			if (bBatchInitError)
			{
				CIG_TRACE_WARNING({ ETraceTag::Cargo }, "[$$] Batch init error for parentId[$$] gridId[$$]", __FUNCTION__, parentId, gridId);
				cb(false);
				return;
			}

			if (batchInit.resourceInits.empty())
			{
				cb(true);
				return;
			}

			batchInit.callback = [parentId, cb = std::move(cb)](uint64 batchInitRequestId, EResourceContainerResult batchInitResult) mutable
			{
				CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

				if (batchInitResult == EResourceContainerResult::Success)
				{
					cb(true);
					return;
				}

				CIG_TRACE_WARNING(
					{ ETraceTag::Cargo },
					"[$$] Batch init resource containers Failed for parent id [$$] with the error [$$]",
					__FUNCTION__,
					parentId,
					SerializedMetaDataEnumLookupFromValue(batchInitResult));
				cb(false);
			};
		});
}

SWarehouseOrderStatus* CWarehouseManager::CheckCurrentAsyncStatus(SWarehouseOrderStatus& tempStatus, SWriteLockedValue<TPlayerPackingStatuses>& w)
{
	SWarehousePlayerPackingStatus* pPlayerStatus = GetPlayerPackingStatus(tempStatus.GetPlayerId(), w);
	if (pPlayerStatus == nullptr)
	{
		if (tempStatus.GetStatusProgress() == EWarehouseStatusProgress::kFinished)
		{
			CIG_TRACE_WARNING({ ETraceTag::Cargo }, "[$$] failed to find status to finalize, but should have been finished, finishing by default.", "CheckCurrentAsyncStatus");
			LogLocationError(tempStatus.GetPlayerId(), tempStatus.GetLocationId(), tempStatus.GetVehicleId());
			const SWarehouseStatusQuery query(tempStatus);
			CancelAllOrdersForStatus(query);
		}
		return nullptr;
	}

	return &pPlayerStatus->orderStatus;
}

int32 CWarehouseManager::CreateCurrentDeletionAndTransferRequests(SWarehouseOrderStatus& status, TDeletionRequests& deletionRequests, SWarehouseTransferRequests& transferRequests, TResourceValueMap& outResourceValues)
{
	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	SWarehousePlayerPackingStatus* pPlayerStatus = GetPlayerPackingStatus(status.GetPlayerId(), playerStatuses);
	if (pPlayerStatus == nullptr)
	{
		return 0;
	}

	const uint32 locationId = status.GetLocationId();
	SWarehouseOrder& currentOrder = status.CurrentOrder();
	transferRequests.targetInventoryId = SInventoryId::Location(currentOrder.removalPersonalInventoryId, locationId);

	SCargoHaulingOrder haulingOrder;
	int32 totalDeleteCount = 0;

	for (const SWarehouseGridBatchEntries& gridBatch : pPlayerStatus->unpackingPlan.currentBatchEntries)
	{
		const SInventoryId sourceInvId = SInventoryId::Container(gridBatch.gridId);
		for (const ContainerPacking::SItem* pUnpackedEntry : gridBatch.gridEntries)
		{
			CRY_ASSERT(pUnpackedEntry);
			CRY_ASSERT(pUnpackedEntry->creationRequest.quantity < 0 || pUnpackedEntry->creationRequest.quantity == 1);

			if (pUnpackedEntry->creationRequest.quantity == -1)
			{
				if (status.CurrentOrder().IsMissionOrder())
				{
					TryAddHaulingMissionItemInHaulingOrder(pPlayerStatus->orderStatus.CurrentOrder(), *pUnpackedEntry, haulingOrder);
				}

				deletionRequests[sourceInvId].emplace_back(pUnpackedEntry->entityId, pUnpackedEntry->creationRequest.entityClassGUID, 1, pUnpackedEntry->creationRequest.ownerId);
				++totalDeleteCount;
			}
			else if (pUnpackedEntry->creationRequest.quantity == 1)
			{
				SMoveItemRequest moveRequest;
				moveRequest.itemGEID = pUnpackedEntry->entityId;
				moveRequest.itemClassGUID = pUnpackedEntry->pEntityClass->GetClassGUID();
				moveRequest.legalOwnerGEID = pUnpackedEntry->creationRequest.ownerId;
				moveRequest.rank = InventoryUtils::GenerateRank();
				transferRequests.moveItemRequests[gridBatch.gridId].push_back(moveRequest);
			}
		}
	}

	if (!haulingOrder.items.empty())
	{
		IMissionService* pMissionService = gEnv->pMissionSystem->GetIMissionService();
		SWarehouseOrder& order = status.CurrentOrder();
		pMissionService->CargoOrderDelivered(haulingOrder, order.locationId, order.missionGUID, order.playerId).Detach();
	}

	return totalDeleteCount;
}

void CWarehouseManager::TickCurrentStatus(SWarehousePlayerPackingStatus& playerStatus, const CTimeValue& currentTime)
{
	SWarehouseOrderStatus& status = playerStatus.orderStatus;
	SWarehouseOrder& currentOrder = status.CurrentOrder();

	if (currentOrder.orderProgress == EWarehouseOrderProgress::kNone)
	{
		if (IsAddOrderType(currentOrder.type))
		{
			int32 nextContainerIdx = 0;
			int32 nextItemIdx = 0;
			FindNextValidPackingIndex(playerStatus.packingPlan, nextContainerIdx, nextItemIdx);
			if (nextContainerIdx == -1)
			{
				CRY_ASSERT(currentOrder.numEntitiesProcessed == currentOrder.entityCount);
				currentOrder.orderProgress = EWarehouseOrderProgress::kFinished;
				UpdatePersistentProgress(status, CigFunction<void(bool)>());
			}
		}
		else if (currentOrder.type == EWarehouseOrderType::Sell || currentOrder.type == EWarehouseOrderType::Deliver)
		{
			int32 nextContainerIdx = 0;
			int32 nextItemIdx = 0;
			FindNextValidUnpackingIndex(playerStatus.unpackingPlan, nextContainerIdx, nextItemIdx);
			if (nextContainerIdx == -1)
			{
				CRY_ASSERT(currentOrder.numEntitiesProcessed == currentOrder.entityCount);
				status.CurrentOrder().orderProgress = EWarehouseOrderProgress::kFinished;
				if (currentOrder.type == EWarehouseOrderType::Deliver)
				{
					SCEvt_Warehouse_Mission_Order_Finished evt(status.CurrentOrder());
					DispatchEvent(status.CurrentOrder().playerId, evt);
				}
				InsertRepackOrder(playerStatus);
				UpdatePersistentProgress(status, CigFunction<void(bool)>());
			}
		}

		if (status.CurrentOrder().orderProgress == EWarehouseOrderProgress::kFinished)
		{
			return;
		}

		if (IsAddOrderType(status.CurrentOrder().type))
		{
			InitializeNextPackingBatch(status);
		}
		else if (status.CurrentOrder().type == EWarehouseOrderType::Sell || status.CurrentOrder().type == EWarehouseOrderType::Deliver)
		{
			InitializeNextUnpackingBatch(status);
		}

		if (!status.IsAutoOrderStatus())
		{
			const float loadRate = status.GetLoadRateByOrder(status.CurrentOrder());
			const float nextProcessTime = static_cast<float>(status.currentPackBatchAmount.GetStandardCargoUnits() * static_cast<double>(loadRate));
			const float secondsLeft = (status.currentProcessTimer.Elapsed() ? status.currentProcessTimer.GetSecondsLeft() : 0.0f) + nextProcessTime;
			CRY_ASSERT(secondsLeft <= nextProcessTime);
			status.currentProcessTimer.Reset(secondsLeft);
		}

		CRY_ASSERT(status.currentPackBatchAmount != 0 || status.CurrentOrder().type == EWarehouseOrderType::Repack || currentOrder.type == EWarehouseOrderType::AutomatedSell);
		currentOrder.orderProgress = EWarehouseOrderProgress::kProcessing;
	}
	else if (currentOrder.orderProgress != EWarehouseOrderProgress::kProcessing)
	{
		return;
	}

	if (status.currentProcessTimer.GetSecondsLeft() > 0.0f && !status.IsAutoOrderStatus())
	{
		return;
	}

	status.CurrentOrder().packingNumEntitiesProcessed += status.currentPackBatchNumEntities;
	int32 processedCount = 0;
	for (const SWarehouseOrder& order : status.orders)
	{
		processedCount += order.packingNumEntitiesProcessed;
	}
	status.currentPackingProcessedCount = processedCount;

	SCargoAmount processedAmount;
	for (const SWarehouseOrder& order : status.orders)
	{
		processedAmount += order.GetPackingProcessedAmount();
	}
	status.currentPackingProcessedAmount = processedAmount;

	if (status.currentTotalPackingCount != 0)
	{
		CRY_ASSERT(status.currentTotalPackingCount > 0);
		status.currentProgressPercent = static_cast<float>(status.currentPackingProcessedCount) / static_cast<float>(status.currentTotalPackingCount);
	}
	else
	{
		status.currentProgressPercent = 0.0f;
	}
	switch (currentOrder.type)
	{
		case EWarehouseOrderType::Buy:
		case EWarehouseOrderType::Pickup:
		case EWarehouseOrderType::AutomatedBuy:
		case EWarehouseOrderType::Repack:
		{
			currentOrder.numEntitiesProcessed += status.currentPackBatchNumEntities;
			if (currentOrder.numEntitiesProcessed > currentOrder.entityCount)
			{
				CIG_TRACE_WARNING(
					{ ETraceTag::Cargo },
					"Processed more entities than expected. resource[$$] processed[$$] expected[$$]",
					cigTraceFld_GUID(currentOrder.entityGuid),
					currentOrder.numEntitiesProcessed,
					currentOrder.entityCount);
				const SWarehouseStatusQuery logQuery(status);
				LogLocationError(logQuery.playerId, logQuery.locationId, logQuery.vehicleId);
				const SWarehouseStatusQuery cancelQuery(status);
				CancelAllOrdersForStatus(cancelQuery);
				break;
			}

			if (currentOrder.type == EWarehouseOrderType::Pickup || currentOrder.type == EWarehouseOrderType::Repack)
			{
				ProcessInventoryLoadBatch(playerStatus);
			}
			else
			{
				ProcessBuyBatch(playerStatus);
			}
			break;
		}
		case EWarehouseOrderType::Sell:
		case EWarehouseOrderType::Deliver:
		case EWarehouseOrderType::AutomatedSell:
		{
			ProcessSellBatch(playerStatus);
			break;
		}
		default:
		{
			break;
		}
	}
}

void CWarehouseManager::ProcessBuyBatch(SWarehousePlayerPackingStatus& playerStatus)
{
	playerStatus.orderStatus.CurrentOrder().orderProgress = EWarehouseOrderProgress::kBatchProcessing;
	UpdatePersistentProgress(playerStatus.orderStatus, CigFunction<void(bool)>());

	SWarehousePackingPlan& vehiclePackingPlan = playerStatus.packingPlan;
	CRY_ASSERT(!vehiclePackingPlan.currentBatchEntries.empty());

	playerStatus.orderStatus.asyncProcessCount = static_cast<int32>(vehiclePackingPlan.currentBatchEntries.size());
	for (SWarehouseGridBatchEntries& gridBatch : vehiclePackingPlan.currentBatchEntries)
	{
		const EntityId vehicleId = playerStatus.orderStatus.GetVehicleId();
		const EntityId gridId = gridBatch.gridId;
		const EntityId playerId = playerStatus.orderStatus.GetPlayerId();

		for (ContainerPacking::SItem* rPackedEntry : gridBatch.gridEntries)
		{
			CRY_ASSERT(rPackedEntry);
			CRY_ASSERT(rPackedEntry->resourceValueMap.empty());
			GetValueMapForCargoEntryFromDefaultComposition(*rPackedEntry, rPackedEntry->resourceValueMap, false);
		}

		SWarehouseOrderStatus statusCopy = playerStatus.orderStatus;
		CreateGridItems(vehicleId, gridId, playerId, gridBatch.gridEntries, [this, statusCopy](bool success) mutable
		{
			SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
			SWarehouseOrderStatus* pStatus = CheckCurrentAsyncStatus(statusCopy, playerStatuses);
			if (pStatus == nullptr)
			{
				return;
			}

			if (!success)
			{
				CIG_TRACE_WARNING({ ETraceTag::Cargo }, "[$$] Call failed result[$$]", "ProcessBuyBatch::CreateGridItems", "fail");
				const SWarehouseStatusQuery logQuery(*pStatus);
				LogLocationError(logQuery.playerId, logQuery.locationId, logQuery.vehicleId);
				const SWarehouseStatusQuery stopQuery(*pStatus);
				StopOrderStatus(stopQuery);
				return;
			}

			CRY_ASSERT(pStatus->asyncProcessCount > 0);
			if (--pStatus->asyncProcessCount == 0)
			{
				pStatus->CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
			}
		});
	}
}

void CWarehouseManager::ProcessInventoryLoadBatch(SWarehousePlayerPackingStatus& playerStatus)
{
	SWarehouseOrder& currentOrder = playerStatus.orderStatus.CurrentOrder();
	currentOrder.orderProgress = EWarehouseOrderProgress::kBatchProcessing;
	UpdatePersistentProgress(playerStatus.orderStatus, CigFunction<void(bool)>());

	if (currentOrder.type == EWarehouseOrderType::Repack)
	{
		CRY_ASSERT(currentOrder.removalPersonalInventoryId != INVALID_ENTITYID);
		currentOrder.pickupInventoryId = currentOrder.removalPersonalInventoryId;
	}

	CRY_ASSERT(currentOrder.pickupInventoryId != INVALID_ENTITYID);
	const SWarehousePackingPlan& vehiclePackingPlan = playerStatus.packingPlan;
	CRY_ASSERT(!vehiclePackingPlan.currentBatchEntries.empty());

	SInventoryId inventoryId = currentOrder.GetInventoryId();
	serviceprotocol::pagination::SPageRequest pageRequest;
	SInventoryEntityQuery query;
	query.m_page = pageRequest;
	query.m_orderBy = 0;
	query.m_inventoryId = inventoryId;
	query.m_queryType = EInventoryQueryType::QUERY_INVENTORY;

	SWarehousePlayerPackingStatus statusCopy = playerStatus;
	IInventoryContainerManager* pInventoryContainerManager = gEnv->pGame->GetIInventoryContainerManager();
	pInventoryContainerManager->AsyncQueryInventory(
		inventoryId,
		query,
		[this, statusCopy](uint64, EInventoryContainerRequestResult result, serviceprotocol::pagination::SPaginationInfo&&, SInventoryQueryResult&& response) mutable
		{
			SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
			SWarehousePlayerPackingStatus* pPlayerStatus = GetPlayerPackingStatus(statusCopy.orderStatus.GetPlayerId(), playerStatuses);
			if (pPlayerStatus == nullptr)
			{
				return;
			}

			SWarehouseOrderStatus* pStatus = &pPlayerStatus->orderStatus;
			if (result != EInventoryContainerRequestResult::Success)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] Call failed result[$$]", "ProcessInventoryLoadBatch::AsyncQueryInventory", "fail");
				SWarehouseStatusQuery failQuery(*pStatus);
				LogLocationError(failQuery.playerId, failQuery.locationId, failQuery.vehicleId);
				StopOrderStatus(SWarehouseStatusQuery(*pStatus));
				return;
			}

			VectorMap<CryGUID, std::map<EntityId, int32>, std::less<CryGUID>, TempAllocator<std::pair<CryGUID, std::map<EntityId, int32>>>> classQuantity;
			for (const EntityGraph::SEntityNode& node : response.entities)
			{
				const EntityGraph::SPersistentEntityData& entityData = node.entityData;
				const int32 stackSize = entityData.m_stackSize;
				const IEntityClass* pClass = entityData.GetClass();
				const CryGUID classGuid = pClass->GetClassGUID();
				classQuantity[classGuid][entityData.m_entityGEID] = stackSize;
			}

			struct SUnstackRequestCache
			{
				SInventoryId sourceInventoryId;
				SInventoryId destinationInventoryId;
				uint64 index = 0;
			};

			pStatus->asyncProcessCount = static_cast<int32>(pPlayerStatus->vehiclePackingPlan.currentBatchEntries.size());
			SCargoHaulingOrder haulingOrder;
			std::map<EntityId, SUnstackRequestCache, std::less<EntityId>, TempAllocator<std::pair<const EntityId, SUnstackRequestCache>>> unstackRequestMap;
			std::map<SInventoryId, std::map<SInventoryId, SUnstackEntityRequest, std::less<SInventoryId>, TempAllocator<std::pair<const SInventoryId, SUnstackEntityRequest>>>, std::less<SInventoryId>, TempAllocator<std::pair<const SInventoryId, std::map<SInventoryId, SUnstackEntityRequest, std::less<SInventoryId>, TempAllocator<std::pair<const SInventoryId, SUnstackEntityRequest>>>>>> unstackRequests;

			for (const SWarehouseGridBatchEntries& gridBatch : pPlayerStatus->vehiclePackingPlan.currentBatchEntries)
			{
				for (const ContainerPacking::SItem* pEntry : gridBatch.gridEntries)
				{
					if (pEntry == nullptr)
					{
						CRY_ASSERT(pEntry);
						CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] Call failed result[$$]", "ProcessInventoryLoadBatch::AsyncQueryInventory", "Entry ptr null.");
						SWarehouseStatusQuery failQuery(*pStatus);
						LogLocationError(failQuery.playerId, failQuery.locationId, failQuery.vehicleId);
						StopOrderStatus(SWarehouseStatusQuery(*pStatus));
						return;
					}

					const CryGUID entryClassGuid = pEntry->pEntityClass->GetClassGUID();
					VectorMap<CryGUID, std::map<EntityId, int32>, std::less<CryGUID>, TempAllocator<std::pair<CryGUID, std::map<EntityId, int32>>>>::iterator classIter = classQuantity.find(entryClassGuid);
					if (classIter == classQuantity.end())
					{
						CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] Call failed result[$$]", "ProcessInventoryLoadBatch::AsyncQueryInventory", "Expected entity class not found.");
						SWarehouseStatusQuery failQuery(*pStatus);
						LogLocationError(failQuery.playerId, failQuery.locationId, failQuery.vehicleId);
						StopOrderStatus(SWarehouseStatusQuery(*pStatus));
						return;
					}

					if (pStatus->CurrentOrder().IsMissionOrder())
					{
						TryAddHaulingMissionItemInHaulingOrder(pStatus->CurrentOrder(), *pEntry, haulingOrder);
					}

					std::map<EntityId, int32>::iterator entityIter = classIter->second.begin();
					--entityIter->second;
					const EntityId entityId = entityIter->first;
					if (entityIter->second <= 0)
					{
						classIter->second.erase(entityId);
						if (classIter->second.empty())
						{
							classQuantity.erase(pEntry->pEntityClass->GetClassGUID());
						}
					}

					SUnstackEntityRequestParams* pUnstackParams = nullptr;
					std::map<EntityId, SUnstackRequestCache, std::less<EntityId>, TempAllocator<std::pair<const EntityId, SUnstackRequestCache>>>::iterator cacheIter = unstackRequestMap.find(entityId);
					if (cacheIter != unstackRequestMap.end())
					{
						SUnstackEntityRequest& existingRequest = unstackRequests[cacheIter->second.sourceInventoryId][cacheIter->second.destinationInventoryId];
						pUnstackParams = &existingRequest.unstackParams[cacheIter->second.index];
					}
					else
					{
						const SInventoryId sourceInventoryId = pStatus->CurrentOrder().GetInventoryId();
						const SInventoryId destinationInventoryId = SInventoryId::Container(gridBatch.gridId);
						SUnstackEntityRequest& newRequest = unstackRequests[sourceInventoryId][destinationInventoryId];
						newRequest.sourceInventoryId = sourceInventoryId;
						newRequest.destinationInventoryId = destinationInventoryId;

						SUnstackRequestCache& cacheEntry = unstackRequestMap[entityId];
						cacheEntry.sourceInventoryId = sourceInventoryId;
						cacheEntry.destinationInventoryId = destinationInventoryId;
						cacheEntry.index = newRequest.unstackParams.size();

						pUnstackParams = &newRequest.unstackParams.emplace_back();
						pUnstackParams->entityId = entityId;
					}

					++pUnstackParams->quantity;
					pUnstackParams->ranks.emplace_back(pEntry->rank);
				}
			}

			if (!haulingOrder.items.empty())
			{
				IMissionService* pMissionService = gEnv->pMissionSystem->GetIMissionService();
				const SWarehouseOrder& orderRef = pStatus->CurrentOrder();
				pMissionService->CargoOrderCollected(haulingOrder, orderRef.locationId, orderRef.missionGUID, orderRef.playerId).Detach();
			}

			eastl::vector<CFuture<CigError>> futures;
			for (std::pair<const SInventoryId, std::map<SInventoryId, SUnstackEntityRequest, std::less<SInventoryId>, TempAllocator<std::pair<const SInventoryId, SUnstackEntityRequest>>>>& sourceEntry : unstackRequests)
			{
				for (std::pair<const SInventoryId, SUnstackEntityRequest>& destEntry : sourceEntry.second)
				{
					SUnstackEntityRequest& unstackReq = destEntry.second;
					if (!unstackReq.unstackParams.empty())
					{
						std::pair<CPromise<CigError>, CFuture<CigError>> promiseFuture = future::MakePromise<CigError>();
						const SInventoryId srcInvId = unstackReq.sourceInventoryId;
						const SInventoryId dstInvId = unstackReq.destinationInventoryId;
						IInventoryContainerManager* pInvMgr = gEnv->pGame->GetIInventoryContainerManager();
						pInvMgr->AsyncUnstackEntities(
							unstackReq,
							[promise = std::move(promiseFuture.first), srcInvId, dstInvId](uint64, EInventoryContainerRequestResult unstackResult) mutable
							{
								if (unstackResult == EInventoryContainerRequestResult::Success)
								{
									promise.Resolve(CigError());
									return;
								}

								CIG_TRACE_ERROR(
									PROFILE_GAME_CARGO,
									"[$$] Call failed result[$$], sourceInventoryId[$$], destinationInventoryId[$$]",
									"ProcessInventoryLoadBatch::AsyncUnstackEntities",
									static_cast<int32>(unstackResult),
									srcInvId,
									dstInvId);
								promise.Resolve(CigError(ECigErrorCode::FAILED_PRECONDITION, "ProcessInventoryLoadBatch::AsyncUnstackEntities failed."));
							},
							true);
						futures.emplace_back(std::move(promiseFuture.second));
					}
				}
			}

			SWarehouseOrderStatus orderStatusCopy = *pStatus;
			future::JoinMultiple<CigError>(futures).OnResolved([this, orderStatusCopy](eastl::vector<CigError>&& results) mutable
			{
				SWriteLockedValue<TPlayerPackingStatuses> lockedStatuses(m_playerPackingStatusVec);
				SWarehouseOrderStatus* pActiveStatus = CheckCurrentAsyncStatus(orderStatusCopy, lockedStatuses);
				if (pActiveStatus == nullptr)
				{
					return;
				}

				for (const CigError& error : results)
				{
					if (error.m_status.code_ != ECigErrorCode::OK)
					{
						SWarehouseStatusQuery failQuery(orderStatusCopy);
						LogLocationError(failQuery.playerId, failQuery.locationId, failQuery.vehicleId);
						StopOrderStatus(SWarehouseStatusQuery(orderStatusCopy));
						return;
					}
				}

				CRY_ASSERT(pActiveStatus->asyncProcessCount > 0);
				if (--pActiveStatus->asyncProcessCount == 0)
				{
					pActiveStatus->CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
				}
			}).Detach();
		},
		PROFILE_GAME_CARGO);
}

void CWarehouseManager::ProcessSellBatch(SWarehousePlayerPackingStatus& playerStatus)
{
	SWarehouseOrder& currentOrder = playerStatus.orderStatus.CurrentOrder();
	currentOrder.orderProgress = EWarehouseOrderProgress::kBatchProcessing;

	if (currentOrder.type == EWarehouseOrderType::AutomatedSell)
	{
		ICargoSystem::SEntityClassQuantityEntry removeEntry;
		removeEntry.entityClassGUID = currentOrder.entityGuid;
		removeEntry.quantity = currentOrder.entityCount;
		removeEntry.missionId = currentOrder.missionGUID;

		std::vector<ICargoSystem::SEntityClassQuantityEntry> entries;
		entries.push_back(removeEntry);

		eastl::vector<EntityId> ownerIdSellingFromCpy = currentOrder.ownerIdSellingFrom;
		if (ownerIdSellingFromCpy.empty())
		{
			ownerIdSellingFromCpy.push_back(currentOrder.playerId);
		}

		SWarehouseOrderStatus statusCopy = playerStatus.orderStatus;
		gEnv->pCargoSystem->AsyncRemoveCargo_DGS(
			currentOrder.vehicleId,
			std::move(entries),
			std::vector<EntityId>(),
			SInventoryId::INVALID,
			std::move(ownerIdSellingFromCpy),
			[this, statusCopy](uint64, ECargoRemoveResourcesResult result) mutable
			{
				if (result != ECargoRemoveResourcesResult::Success)
				{
					CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] Cargo unpacking failed. [$$]", "AsyncRemoveCargo_DGS", SerializedEnumToString(result));
					SWarehouseStatusQuery failQuery(statusCopy);
					LogLocationError(failQuery.playerId, failQuery.locationId, failQuery.vehicleId);
					StopOrderStatus(SWarehouseStatusQuery(statusCopy));
				}
				else
				{
					SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
					SWarehouseOrderStatus* pStatus = CheckCurrentAsyncStatus(statusCopy, playerStatuses);
					if (pStatus != nullptr)
					{
						pStatus->CurrentOrder().orderProgress = EWarehouseOrderProgress::kCompleted;
					}
				}
			});
		return;
	}

	SWarehouseTransferRequests transferRequests;
	TResourceValueMap splitResources;
	const int32 processedCount = CreateCurrentDeletionAndTransferRequests(playerStatus.orderStatus, playerStatus.orderStatus.deletionRequests, transferRequests, splitResources);
	playerStatus.orderStatus.CurrentOrder().numEntitiesProcessed += processedCount;

	if (transferRequests.moveItemRequests.empty())
	{
		PerformDeletionRequests(playerStatus.orderStatus);
		return;
	}

	playerStatus.orderStatus.asyncProcessCount = static_cast<int32>(transferRequests.moveItemRequests.size());
	for (const std::pair<EntityId, std::vector<SMoveItemRequest>>& entry : transferRequests.moveItemRequests)
	{
		std::vector<EntityId> transferIds;
		transferIds.reserve(entry.second.size());
		std::vector<CryStringT<char>> transferRanks;
		transferIds.reserve(entry.second.size());

		for (const SMoveItemRequest& moveReq : entry.second)
		{
			transferIds.push_back(moveReq.itemGEID);
			transferRanks.push_back(moveReq.rank);
		}

		std::vector<EntityId> transferIdsCopy = transferIds;
		SWarehouseOrderStatus statusCopy = playerStatus.orderStatus;
		IInventoryContainerManager* pInventoryContainerManager = gEnv->pGame->GetIInventoryContainerManager();
		pInventoryContainerManager->AsyncTransferEntityAggregates(
			playerStatus.orderStatus.GetPlayerId(),
			SInventoryId::Container(entry.first),
			transferRequests.targetInventoryId,
			std::move(transferIds),
			std::move(transferRanks),
			[this, statusCopy, transferIdsCopy = std::move(transferIdsCopy)](uint64, EInventoryContainerRequestResult moveRequestResult) mutable
			{
				SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
				SWarehouseOrderStatus* pStatus = CheckCurrentAsyncStatus(statusCopy, playerStatuses);
				if (pStatus == nullptr)
				{
					return;
				}

				if (moveRequestResult != EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] Cargo packing failed. [$$]", "AsyncTransferItems", SerializedEnumToString(moveRequestResult));
					SWarehouseStatusQuery failQuery(*pStatus);
					LogLocationError(failQuery.playerId, failQuery.locationId, failQuery.vehicleId);
					StopOrderStatus(SWarehouseStatusQuery(*pStatus));
					return;
				}

				std::vector<EntityId>& repackEntityIds = pStatus->CurrentOrder().repackEntityIds;
				repackEntityIds.insert(repackEntityIds.end(), transferIdsCopy.begin(), transferIdsCopy.end());

				CRY_ASSERT(pStatus->asyncProcessCount > 0);
				if (--pStatus->asyncProcessCount == 0)
				{
					if (pStatus->deletionRequests.empty())
					{
						pStatus->CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
						UpdatePersistentProgress(*pStatus, CigFunction<void(bool)>());
					}
					else
					{
						PerformDeletionRequests(*pStatus);
					}
				}
			},
			false);
	}
}

void CWarehouseManager::InsertRepackOrder(SWarehousePlayerPackingStatus& playerStatus)
{
	const EntityId playerId = playerStatus.orderStatus.GetPlayerId();
	if (!PlayerHasActiveOrder(playerId))
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] active order status", "Missing");
		SWarehouseStatusQuery query(playerStatus.orderStatus);
		LogLocationError(query.playerId, query.locationId, query.vehicleId);
		return;
	}

	SWarehouseOrder& currentOrder = playerStatus.orderStatus.CurrentOrder();
	if (!currentOrder.repackEntityIds.empty())
	{
		SWarehouseOrder repackOrder;
		repackOrder.playerId = playerStatus.orderStatus.GetPlayerId();
		repackOrder.locationId = playerStatus.orderStatus.GetLocationId();
		repackOrder.vehicleId = playerStatus.orderStatus.GetVehicleId();
		repackOrder.entityCount = static_cast<int32>(currentOrder.repackEntityIds.size());
		repackOrder.price = 0.0;
		repackOrder.entityGuid = CryGUID::Null();
		repackOrder.type = EWarehouseOrderType::Repack;
		repackOrder.numEntitiesProcessed = 0;
		repackOrder.packingNumEntitiesProcessed = 0;
		repackOrder.orderProgress = EWarehouseOrderProgress::kNone;
		repackOrder.repackEntityIds = currentOrder.repackEntityIds;
		repackOrder.removalPersonalInventoryId = currentOrder.removalPersonalInventoryId;

		playerStatus.orderStatus.InsertCurrentRepackOrder(repackOrder);
		playerStatus.orderStatus.CurrentOrder().repackEntityIds.clear();
		UpdateTotalStatusTime(playerStatus);
	}
}

void CWarehouseManager::PerformDeletionRequests(SWarehouseOrderStatus& status)
{
	TDeletionRequests copyRequests = status.deletionRequests;
	eastl::vector<CFuture<EInventoryContainerRequestResult>> futures;
	futures.reserve(copyRequests.size());

	for (std::pair<SInventoryId, std::vector<SDeleteItemRequestParams>>& entry : copyRequests)
	{
		std::pair<CPromise<EInventoryContainerRequestResult>, CFuture<EInventoryContainerRequestResult>> promiseFuture = future::MakePromise<EInventoryContainerRequestResult>();
		SDeleteItemRequest deleteItemRequest;
		deleteItemRequest.inventoryId = entry.first;
		deleteItemRequest.deleteParams = std::move(entry.second);

		const SInventoryId inventoryId = entry.first;
		IInventoryContainerManager* pInventoryContainerManager = gEnv->pGame->GetIInventoryContainerManager();
		pInventoryContainerManager->AsyncDeleteItems(
			deleteItemRequest,
			[inventoryId, promise = std::move(promiseFuture.first)](uint64, EInventoryContainerRequestResult deleteResult) mutable
			{
				if (deleteResult == EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_DEBUG(PROFILE_GAME_CARGO, "Success on deleting entities from inventory[$$]", inventoryId);
				}
				else
				{
					CIG_TRACE_WARNING(PROFILE_GAME_CARGO, "Failure on deleting entities from inventory[$$]", inventoryId);
				}

				promise.Resolve(deleteResult);
			});
		futures.emplace_back(std::move(promiseFuture.second));
	}

	SWarehouseOrderStatus statusCopy = status;
	future::JoinMultiple<EInventoryContainerRequestResult>(futures).OnResolved([this, statusCopy](eastl::vector<EInventoryContainerRequestResult>&& results) mutable
	{
		EInventoryContainerRequestResult failedResult = EInventoryContainerRequestResult::Success;
		for (const EInventoryContainerRequestResult result : results)
		{
			if (result != EInventoryContainerRequestResult::Success)
			{
				failedResult = result;
				break;
			}
		}

		SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
		SWarehouseOrderStatus* pStatus = CheckCurrentAsyncStatus(statusCopy, playerStatuses);
		if (pStatus == nullptr)
		{
			if (failedResult == EInventoryContainerRequestResult::Success)
			{
				UpdatePersistentProgress(statusCopy, CigFunction<void(bool)>());
			}
			return;
		}

		if (failedResult == EInventoryContainerRequestResult::Success)
		{
			pStatus->CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
			UpdatePersistentProgress(*pStatus, CigFunction<void(bool)>());
			return;
		}

		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] Call failed result[$$]", "PerformDeletionRequests::AsyncDeleteItems", "fail");
		SWarehouseStatusQuery failQuery(*pStatus);
		LogLocationError(failQuery.playerId, failQuery.locationId, failQuery.vehicleId);
		StopOrderStatus(SWarehouseStatusQuery(*pStatus));
	}).Detach();
}

void CWarehouseManager::UpdateDocumentProgress(const SWarehouseOrderStatus& status, CigFunction<void(bool)>&& callback)
{
	const EntityId playerId = status.GetPlayerId();
	SWarehouseOrderStatus statusCopy = status;
	std::vector<EntityId> playerIds = { playerId };
	AsyncQueryPlayerDocumentOrders(
		std::move(playerIds),
		[playerId, statusCopy, callback = std::move(callback)](EWarehouseOrderResult result, uint64, TPlayerOrdersMap&& playersOrders) mutable
		{
			if (result != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$], failed result [$$]", "CWarehouseManager::UpdateDocumentProgress::AsyncQueryPlayerDocumentOrders", SerializedEnumToString(result));
				LogLocationError(statusCopy.GetPlayerId(), statusCopy.GetLocationId(), statusCopy.GetVehicleId());
				if (callback)
				{
					callback(false);
				}
				return;
			}

			TPlayerOrdersMap::iterator playerIter = playersOrders.find(playerId);
			if (playerIter == playersOrders.end())
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$], failed result to find player id.", "CWarehouseManager::UpdateDocumentProgress::AsyncQueryPlayerDocumentOrders");
				LogLocationError(statusCopy.GetPlayerId(), statusCopy.GetLocationId(), statusCopy.GetVehicleId());
				if (callback)
				{
					callback(false);
				}
				return;
			}

			std::shared_ptr<SEntityDocumentWarehouseOrder> pWarehouseOrderDocument = std::make_shared<SEntityDocumentWarehouseOrder>(statusCopy.GetPlayerId());
			for (const std::pair<uint32, TVehicleOrdersMap>& locationEntry : playerIter->second)
			{
				for (const std::pair<EntityId, std::vector<SWarehouseOrder>>& vehicleEntry : locationEntry.second)
				{
					for (const SWarehouseOrder& order : vehicleEntry.second)
					{
						pWarehouseOrderDocument->orders.push_back(order);
					}
				}
			}

			for (const SWarehouseOrder& statusOrder : statusCopy.orders)
			{
				for (SWarehouseOrder& docOrder : pWarehouseOrderDocument->orders)
				{
					if (docOrder.IsSameOrder(statusOrder))
					{
						docOrder.playerId = statusOrder.playerId;
						docOrder.locationId = statusOrder.locationId;
						docOrder.vehicleId = statusOrder.vehicleId;
						docOrder.entityCount = statusOrder.entityCount;
						docOrder.type = statusOrder.type;
						docOrder.price = statusOrder.price;
						docOrder.numEntitiesProcessed = statusOrder.numEntitiesProcessed;
						docOrder.packingNumEntitiesProcessed = statusOrder.packingNumEntitiesProcessed;
						docOrder.orderProgress = statusOrder.orderProgress;
						docOrder.pickupInventoryId = statusOrder.pickupInventoryId;
						docOrder.removalPersonalInventoryId = statusOrder.removalPersonalInventoryId;
						docOrder.beginTimeValue = statusOrder.beginTimeValue;
						docOrder.durationTimeValue = statusOrder.durationTimeValue;
						docOrder.repackEntityIds = statusOrder.repackEntityIds;
						docOrder.missionObjectiveId = statusOrder.missionObjectiveId;
						docOrder.debugRatePerSCU = statusOrder.debugRatePerSCU;
						docOrder.debugBatchSize = statusOrder.debugBatchSize;
						docOrder.ownerIdSellingFrom = statusOrder.ownerIdSellingFrom;
					}
				}
			}

			CRY_ASSERT(!pWarehouseOrderDocument->orders.empty());

			std::vector<std::shared_ptr<IEntityDocument>, TempAllocator<std::shared_ptr<IEntityDocument>>> upsertDocuments;
			upsertDocuments.emplace_back(pWarehouseOrderDocument);

			IEntityDocumentService* pDocumentService = gEnv->pCIGServices->GetExternal()->GetEntityDocumentService();
			pDocumentService->UpsertDocuments(upsertDocuments, PROFILE_GAME_CARGO).OnResolved([callback = std::move(callback)](CigOptionalErrorResult<CigError>&& upsertResult) mutable
			{
				if (upsertResult)
				{
					if (callback)
					{
						callback(true);
					}
				}
				else
				{
					CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "UpdateDocumentProgress::UpsertDocument Fail", "Unexpected error when attempting to Upsert document service with document Error: [$$]", upsertResult.GetError());
					if (callback)
					{
						callback(false);
					}
				}
			}).Detach();
		});
}

void CWarehouseManager::UpdatePersistentProgress(const SWarehouseOrderStatus& status, CigFunction<void(bool)>&& callback)
{
	if (g_pCargoSystemCVars->g_cargo.useWarehouseEDS != 0)
	{
		UpdateDocumentProgress(status, std::move(callback));
	}
	else
	{
		UpdateFreeFormProgress(status, std::move(callback));
	}
}

void CWarehouseManager::UpsertDocumentOrderMap(TPlayerOrderEntries&& newValues, CigFunction<void(bool)>&& callback)
{
	CRY_ASSERT(!newValues.empty());

	std::vector<std::shared_ptr<IEntityDocument>, TempAllocator<std::shared_ptr<IEntityDocument>>> upsertDocuments;
	for (const std::pair<EntityId, TLocationOrdersMap>& playerEntry : newValues)
	{
		std::shared_ptr<SEntityDocumentWarehouseOrder> pWarehouseOrderDocument = std::make_shared<SEntityDocumentWarehouseOrder>(playerEntry.first);
		upsertDocuments.emplace_back(pWarehouseOrderDocument);
		for (const std::pair<uint32, TVehicleOrdersMap>& locationEntry : playerEntry.second)
		{
			for (const std::pair<EntityId, std::vector<SWarehouseOrder>>& vehicleEntry : locationEntry.second)
			{
				for (const SWarehouseOrder& order : vehicleEntry.second)
				{
					pWarehouseOrderDocument->orders.push_back(order);
				}
			}
		}
	}

	IEntityDocumentService* pDocumentService = gEnv->pCIGServices->GetExternal()->GetEntityDocumentService();
	pDocumentService->UpsertDocuments(upsertDocuments, PROFILE_GAME_CARGO).OnResolved([callback = std::move(callback)](CigOptionalErrorResult<CigError>&& upsertResult) mutable
	{
		if (upsertResult)
		{
			if (callback)
			{
				callback(true);
			}
		}
		else
		{
			CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "UpdateDocumentProgress::UpsertDocument Fail", "Unexpected error when attempting to Upsert document service with document Error: [$$]", upsertResult.GetError());
		}
	}).Detach();
}

void CWarehouseManager::UpdateFreeFormProgress(const SWarehouseOrderStatus& status, CigFunction<void(bool)>&& callback)
{
	CFreeFormVariable<TLocationOrdersMap>& orderVar = GetOrderFreeFormVariable();
	SWarehouseOrderStatus statusCopy = status;
	std::vector<EntityId> playerIds = { status.GetPlayerId() };
	orderVar.Batch_GetValue(
		playerIds,
		[this, statusCopy, callback = std::move(callback)](EFreeFormVariableResultCode eRes, TPlayerOrdersMap&& getValues) mutable
		{
			if (eRes != EFreeFormVariableResultCode::Success)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] free form error result[$$]", "UpdateFreeFormProgress:Batch_GetValue", static_cast<int32>(eRes));
				LogLocationError(statusCopy.GetPlayerId(), statusCopy.GetLocationId(), statusCopy.GetVehicleId());
				if (callback)
				{
					callback(false);
				}
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());
			for (const std::pair<const EntityId, TLocationOrdersMap>& entry : getValues)
			{
				newValues.emplace_back(entry.first, entry.second);
				if (entry.first == statusCopy.GetPlayerId())
				{
					CRY_ASSERT(!newValues.empty());
					std::vector<SWarehouseOrder>& vehicleOrders = newValues.back().second[statusCopy.GetLocationId()][statusCopy.GetVehicleId()];
					CryGUID lastSellGuid = CryGUID::Null();
					for (const SWarehouseOrder& statusOrder : statusCopy.orders)
					{
						std::vector<SWarehouseOrder>::iterator foundIter = vehicleOrders.end();
						for (std::vector<SWarehouseOrder>::iterator orderIter = vehicleOrders.begin(); orderIter != vehicleOrders.end(); ++orderIter)
						{
							if (orderIter->type == statusOrder.type && orderIter->entityGuid == statusOrder.entityGuid && orderIter->orderProgress != EWarehouseOrderProgress::kCompleted)
							{
								foundIter = orderIter;
								break;
							}
						}

						if (foundIter != vehicleOrders.end())
						{
							foundIter->playerId = statusOrder.playerId;
							foundIter->locationId = statusOrder.locationId;
							foundIter->vehicleId = statusOrder.vehicleId;
							foundIter->entityCount = statusOrder.entityCount;
							foundIter->type = statusOrder.type;
							foundIter->price = statusOrder.price;
							foundIter->numEntitiesProcessed = statusOrder.numEntitiesProcessed;
							foundIter->packingNumEntitiesProcessed = statusOrder.packingNumEntitiesProcessed;
							foundIter->orderProgress = statusOrder.orderProgress;
							foundIter->pickupInventoryId = statusOrder.pickupInventoryId;
							foundIter->removalPersonalInventoryId = statusOrder.removalPersonalInventoryId;
							foundIter->beginTimeValue = statusOrder.beginTimeValue;
							foundIter->durationTimeValue = statusOrder.durationTimeValue;
							foundIter->repackEntityIds = statusOrder.repackEntityIds;
							foundIter->missionObjectiveId = statusOrder.missionObjectiveId;
							foundIter->debugRatePerSCU = statusOrder.debugRatePerSCU;
							foundIter->debugBatchSize = statusOrder.debugBatchSize;
							foundIter->ownerIdSellingFrom = statusOrder.ownerIdSellingFrom;

							if (statusOrder.type == EWarehouseOrderType::Sell || statusOrder.type == EWarehouseOrderType::Deliver)
							{
								lastSellGuid = statusOrder.entityGuid;
							}
						}
						else if (statusOrder.type == EWarehouseOrderType::Repack)
						{
							std::vector<SWarehouseOrder>::iterator sellIter = vehicleOrders.begin();
							for (; sellIter != vehicleOrders.end(); ++sellIter)
							{
								if ((sellIter->type == EWarehouseOrderType::Sell || sellIter->type == EWarehouseOrderType::Deliver) && sellIter->entityGuid == lastSellGuid)
								{
									break;
								}
							}
							vehicleOrders.insert(sellIter + 1, statusOrder);
						}
						else
						{
							CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] Updating status of order not in persistence! This should never happen.", "UpdateFreeFormProgress:Batch_GetValue");
							LogLocationError(statusOrder.playerId, statusOrder.locationId, statusOrder.vehicleId);
							TVehicleOrdersMap vehicleVec;
							vehicleVec.emplace(statusOrder.vehicleId, std::vector<SWarehouseOrder>{ statusOrder });
							TLocationOrdersMap locationMap;
							locationMap.emplace(statusOrder.locationId, vehicleVec);
							newValues.emplace_back(statusOrder.playerId, locationMap);
						}
					}
				}
			}

			SetFreeFormValues(statusCopy.GetPlayerId(), std::move(newValues), std::move(callback));
		});
}

void CWarehouseManager::SetFreeFormValues(const EntityId playerId, TPlayerOrderEntries&& orderEntries, CigFunction<void(bool)>&& callback)
{
	CFreeFormVariable<TLocationOrdersMap>& orderVar = GetOrderFreeFormVariable();
	orderVar.Batch_SetValue(
		orderEntries,
		[playerId, callback = std::move(callback)](EFreeFormVariableResultCode result) mutable
		{
			if (result != EFreeFormVariableResultCode::Success)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] free form error result[$$] for player[$$]", "SetFreeFormValues::Batch_SetValue", static_cast<int32>(result), playerId);
			}
			if (callback)
			{
				callback(result == EFreeFormVariableResultCode::Success);
			}
		});
}

void CWarehouseManager::SetPersistentValues(const EntityId playerId, TPlayerOrderEntries&& orderEntries, CigFunction<void(bool)>&& callback)
{
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		LogWarehouseDocumentNotice(playerId, orderEntries);
	}

	if (g_pCargoSystemCVars->g_cargo.useWarehouseEDS != 0)
	{
		UpsertDocumentOrderMap(std::move(orderEntries), [callback = std::move(callback)](bool success) mutable
		{
			if (callback)
			{
				callback(success);
			}
		});
	}
	else
	{
		SetFreeFormValues(playerId, std::move(orderEntries), [callback = std::move(callback)](bool success) mutable
		{
			if (callback)
			{
				callback(success);
			}
		});
	}
}

uint64 CWarehouseManager::AsyncQueryVehicleOrders(const SWarehouseVehicleOrderQuery& query, TVehicleOrdersCallback&& orderCb)
{
	if (!orderCb)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Callback [$$]", "invalid");
		return INVALID_WAREHOUSE_REQUEST_ID;
	}

	if (query.playerId == INVALID_ENTITYID || query.vehicleIds.empty())
	{
		LogVehicleQueryError(query);
		return INVALID_WAREHOUSE_REQUEST_ID;
	}

	const uint64 requestId = AcquireNextRequestId();
	const EntityId playerId = query.playerId;
	const uint32 locationId = query.locationId;
	std::vector<EntityId> vehicleIds = query.vehicleIds;

	std::vector<EntityId> playerIds = { query.playerId };
	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, playerId, locationId, vehicleIds = std::move(vehicleIds), requestId, orderCb = std::move(orderCb)](EWarehouseOrderResult result, uint64, TPlayerOrdersMap&& playersOrders) mutable
		{
			if (result != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "player order error result[$$]", "AsyncQueryVehicleOrders:AsyncQueryPlayerOrders", static_cast<int32>(result));
				DispatchCallback(requestId, [orderCb = std::move(orderCb), requestId]() mutable
				{
					orderCb(EWarehouseOrderResult::Fail, requestId, std::vector<SWarehouseOrder>());
				});
				return;
			}

			if (playersOrders.empty())
			{
				orderCb(EWarehouseOrderResult::Success, requestId, std::vector<SWarehouseOrder>());
				return;
			}

			TPlayerOrdersMap::iterator playerIter = playersOrders.find(playerId);
			if (playerIter == playersOrders.end())
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "failed to find player id", "AsyncQueryVehicleOrders:AsyncQueryPlayerOrders", 0);
				DispatchCallback(requestId, [orderCb = std::move(orderCb), requestId]() mutable
				{
					orderCb(EWarehouseOrderResult::Fail, requestId, std::vector<SWarehouseOrder>());
				});
				return;
			}

			std::vector<SWarehouseOrder> returnOrderVec;
			for (const std::pair<uint32, TVehicleOrdersMap>& locationEntry : playerIter->second)
			{
				if (locationId == 0 || locationId == locationEntry.first)
				{
					for (const std::pair<EntityId, std::vector<SWarehouseOrder>>& vehicleEntry : locationEntry.second)
					{
						if (std::find(vehicleIds.begin(), vehicleIds.end(), vehicleEntry.first) != vehicleIds.end())
						{
							for (const SWarehouseOrder& order : vehicleEntry.second)
							{
								returnOrderVec.push_back(order);
							}
						}
					}
				}
			}

			DispatchCallback(requestId, [orderCb = std::move(orderCb), requestId, returnOrderVec = std::move(returnOrderVec)]() mutable
			{
				orderCb(EWarehouseOrderResult::Success, requestId, std::move(returnOrderVec));
			});
		});

	return requestId;
}

CFuture<CigResult<SWarehouseRequestSuccessData, CigError>> CWarehouseManager::AsyncQueryPlayerOrdersFuture(std::vector<EntityId>&& playerIds, uint64 requestId)
{
	if (playerIds.empty())
	{
		return future::MakeResolved<CigResult<SWarehouseRequestSuccessData, CigError>>(CigError(ECigErrorCode::NOT_FOUND, "Entities list empty"));
	}

	if (gEnv->bEditor)
	{
		return future::MakeResolved<CigResult<SWarehouseRequestSuccessData, CigError>>(CigError(ECigErrorCode::INVALID_ARGUMENT, "This is not supported in the editor."));
	}

	if (g_pCargoSystemCVars->g_cargo.useWarehouseEDS != 0)
	{
		return AsyncQueryPlayerDocumentOrdersFuture(std::move(playerIds), requestId);
	}

	return future::MakeResolved<CigResult<SWarehouseRequestSuccessData, CigError>>(CigError(ECigErrorCode::INVALID_ARGUMENT, "This is only supported with g_cargo.useWarehouseEDS=1."));
}

CFuture<CigResult<SWarehouseRequestSuccessData, CigError>> CWarehouseManager::AsyncQueryPlayerDocumentOrdersFuture(std::vector<EntityId>&& playerIds, uint64 requestId)
{
	if (requestId == INVALID_WAREHOUSE_REQUEST_ID)
	{
		requestId = AcquireNextRequestId();
	}

	std::vector<IEntityDocumentService::SDocumentQuery, TempAllocator<IEntityDocumentService::SDocumentQuery>> queries;
	queries.reserve(playerIds.size());
	for (const EntityId playerId : playerIds)
	{
		IEntityDocumentService::SDocumentQuery queryWarehouseOrderDoc;
		queryWarehouseOrderDoc.entityId = playerId;
		queryWarehouseOrderDoc.documentClass = EEntityDocumentClass::player_warehouse_order;
		queries.push_back(queryWarehouseOrderDoc);
	}

	IEntityDocumentService* pDocumentService = gEnv->pCIGServices->GetExternal()->GetEntityDocumentService();
	return pDocumentService->GetDocuments(queries, PROFILE_GAME_CARGO).MapAsync([this, playerIds = std::move(playerIds), requestId](CigResult<std::vector<std::shared_ptr<IEntityDocument>>, CigError>&& result) -> CFuture<CigResult<SWarehouseRequestSuccessData, CigError>>
	{
		if (!result)
		{
			CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Failed to Get EntityDocumentWarehouseOrder Docs - Error[$$]", result.GetError());
			return future::MakeResolved<CigResult<SWarehouseRequestSuccessData, CigError>>(std::move(result.GetError()));
		}

		std::vector<std::shared_ptr<IEntityDocument>> documents = std::move(result.GetValue());
		TPlayerOrdersMap locationOrderMap;

		for (const std::shared_ptr<IEntityDocument>& pDocument : documents)
		{
			if (pDocument == nullptr || pDocument->documentClass != EEntityDocumentClass::player_warehouse_order)
			{
				continue;
			}

			const SEntityDocumentWarehouseOrder* pOrderDoc = static_cast<const SEntityDocumentWarehouseOrder*>(pDocument.get());
			for (const SWarehouseOrder& order : pOrderDoc->orders)
			{
				if (order.playerId == INVALID_ENTITYID)
				{
					CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Invalid entity document [$$]", "invalid order");
					return future::MakeResolved<CigResult<SWarehouseRequestSuccessData, CigError>>(CigError(ECigErrorCode::NOT_FOUND, "invalid order"));
				}

				locationOrderMap[order.playerId][order.locationId][order.vehicleId].push_back(order);
			}
		}

		SWarehouseRequestSuccessData successData;
		successData.state = EWarehouseOrderResult::Success;
		successData.warehouseRequestId = requestId;
		successData.orders = std::move(locationOrderMap);
		return future::MakeResolved<CigResult<SWarehouseRequestSuccessData, CigError>>(std::move(successData));
	});
}

uint64 CWarehouseManager::AsyncQueryPlayerOrders(std::vector<EntityId>&& playerIds, TPlayerOrdersCallback&& orderCb)
{
	const uint64 requestId = AcquireNextRequestId();
	AsyncQueryPlayerOrdersFuture(std::move(playerIds), requestId).OnResolved([this, requestId, orderCb = std::move(orderCb)](CigResult<SWarehouseRequestSuccessData, CigError>&& result) mutable
	{
		if (result)
		{
			SWarehouseRequestSuccessData successData = std::move(result.GetValue());
			DispatchCallback(requestId, [orderCb = std::move(orderCb), successData = std::move(successData), requestId]() mutable
			{
				orderCb(successData.state, requestId, std::move(successData.orders));
			});
		}
		else
		{
			DispatchCallback(requestId, [orderCb = std::move(orderCb), result = std::move(result), requestId]() mutable
			{
				orderCb(EWarehouseOrderResult::Fail, requestId, TPlayerOrdersMap());
			});
		}
	}).Detach();
	return requestId;
}

uint64 CWarehouseManager::AsyncQueryPlayerDocumentOrders(std::vector<EntityId>&& playerIds, TPlayerOrdersCallback&& orderCb)
{
	const uint64 requestId = AcquireNextRequestId();
	AsyncQueryPlayerDocumentOrdersFuture(std::move(playerIds), requestId).OnResolved([this, requestId, orderCb = std::move(orderCb)](CigResult<SWarehouseRequestSuccessData, CigError>&& result) mutable
	{
		if (result)
		{
			SWarehouseRequestSuccessData successData = std::move(result.GetValue());
			DispatchCallback(requestId, [orderCb = std::move(orderCb), successData = std::move(successData), requestId]() mutable
			{
				orderCb(successData.state, requestId, std::move(successData.orders));
			});
		}
		else
		{
			DispatchCallback(requestId, [orderCb = std::move(orderCb), result = std::move(result), requestId]() mutable
			{
				orderCb(EWarehouseOrderResult::Fail, requestId, TPlayerOrdersMap());
			});
		}
	}).Detach();
	return requestId;
}

uint64 CWarehouseManager::AddOrders(std::vector<SWarehouseOrder>&& orders, TOrderResultCallback&& cb)
{
	SWarehouseAddRequests::SCallbackOrders callbackOrders;
	const uint64 requestId = AcquireNextRequestId();
	callbackOrders.orders = std::move(orders);
	callbackOrders.callback = std::move(cb);
	callbackOrders.requestId = requestId;
	callbackOrders.result = EWarehouseOrderResult::Success;
	callbackOrders.currentOrderIdx = 0;

	SWriteLockedValue<SWarehouseAddRequests> addRequests(m_addRequests);
	addRequests->orderQueue.emplace_back(std::move(callbackOrders));
	return requestId;
}

uint64 CWarehouseManager::AddOrder(SWarehouseOrder&& order, TOrderResultCallback&& cb)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Server command called on [$$]", "Client");
		return INVALID_WAREHOUSE_REQUEST_ID;
	}

	if (order.IsMissionOrder())
	{
		return AddMissionOrder(std::move(order), std::move(cb));
	}

	const uint64 requestId = AcquireNextRequestId();
	const bool bValidPrice = order.price > 0.0 || order.type == EWarehouseOrderType::AutomatedSell || order.type == EWarehouseOrderType::Repack;
	if (order.playerId == INVALID_ENTITYID
		|| order.locationId == 0
		|| order.vehicleId == INVALID_ENTITYID
		|| order.entityGuid.IsNull()
		|| order.entityCount <= 0
		|| order.type == EWarehouseOrderType::None
		|| !bValidPrice)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Order [$$] requestId[$$]", "invalid", requestId);
		LogLocationError(order.playerId, order.locationId, order.vehicleId);
		DispatchDeferredCallback(requestId, [cb = std::move(cb)](int32) mutable
		{
			cb(EWarehouseOrderResult::Invalid_Parameters, INVALID_WAREHOUSE_REQUEST_ID);
		});
		return INVALID_WAREHOUSE_REQUEST_ID;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 1)
	{
		const char* pClassName = "UNKNOWN";
		if (IEntityClass* pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(order.entityGuid))
		{
			pClassName = pClass->GetName();
		}
		const char* pVehicleName = "UNKNOWN";
		if (IEntityPtr pVehicle = gEnv->pEntitySystem->GetEntityPtr(order.vehicleId))
		{
			pVehicleName = pVehicle->GetName();
		}
		const char* pPlayerName = "UNKNOWN";
		if (IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(order.playerId))
		{
			pPlayerName = pPlayer->GetName();
		}
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Creating a new $$ warehouse order for player $$[$$] at $$[$$] for $$[$$] for $$[$$].",
			SerializedEnumToString(order.type),
			pPlayerName,
			order.playerId,
			GetLocationName(order.locationId),
			order.locationId,
			pVehicleName,
			order.vehicleId,
			pClassName,
			order.entityGuid);
	}

	SWarehouseOrder orderCopy = order;
	std::vector<EntityId> playerIds = { order.playerId };
	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, requestId, orderCopy = std::move(orderCopy), cb = std::move(cb)](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues) mutable
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] free form error result[$$] requestId[$$]", "AddOrder::AsyncQueryPlayerOrders", static_cast<int32>(eRes), requestId);
				LogLocationError(orderCopy.playerId, orderCopy.locationId, orderCopy.vehicleId);
				DispatchCallback(requestId, [cb = std::move(cb), requestId]() mutable
				{
					cb(EWarehouseOrderResult::Fail, requestId);
				});
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());
			bool bFoundPlayer = false;
			std::pair<EntityId, TLocationOrdersMap>* pPlayerEntry = nullptr;
			for (const std::pair<const EntityId, TLocationOrdersMap>& entry : getValues)
			{
				newValues.emplace_back(entry.first, entry.second);
				if (entry.first == orderCopy.playerId)
				{
					bFoundPlayer = true;
					pPlayerEntry = &newValues.back();
				}
			}

			if (!bFoundPlayer)
			{
				TVehicleOrdersMap vehicleVec;
				vehicleVec.emplace(orderCopy.vehicleId, std::vector<SWarehouseOrder>{ orderCopy });
				TLocationOrdersMap locationMap;
				locationMap.emplace(orderCopy.locationId, std::move(vehicleVec));
				newValues.emplace_back(orderCopy.playerId, std::move(locationMap));
			}
			else if (orderCopy.IsAutoOrder())
			{
				std::vector<SWarehouseOrder>& vehicleOrders = pPlayerEntry->second[orderCopy.locationId][orderCopy.vehicleId];
				CTimeValue latestOrderFinishTime(std::numeric_limits<int64>::min());
				for (SWarehouseOrder& existingOrder : vehicleOrders)
				{
					if (!existingOrder.IsAutoOrder())
					{
						continue;
					}

					if (existingOrder.orderProgress != EWarehouseOrderProgress::kCompleted)
					{
						CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] Adding auto order without initializing previous auto orders, requestId[$$]", "AddOrder::AsyncQueryPlayerOrders", requestId);
						LogLocationError(orderCopy.playerId, orderCopy.locationId, orderCopy.vehicleId);
						DispatchCallback(requestId, [cb = std::move(cb), requestId]() mutable
						{
							cb(EWarehouseOrderResult::Fail, requestId);
						});
						return;
					}

					const CTimeValue finishTime = existingOrder.GetAutoOrderFinishTime();
					if (finishTime > latestOrderFinishTime)
					{
						latestOrderFinishTime = finishTime;
					}
				}

				orderCopy.beginTimeValue = latestOrderFinishTime;
				vehicleOrders.push_back(orderCopy);
			}
			else
			{
				std::vector<SWarehouseOrder>& vehicleOrders = pPlayerEntry->second[orderCopy.locationId][orderCopy.vehicleId];
				std::vector<SWarehouseOrder>::iterator foundIter = vehicleOrders.end();
				for (std::vector<SWarehouseOrder>::iterator iter = vehicleOrders.begin(); iter != vehicleOrders.end(); ++iter)
				{
					if (iter->type == orderCopy.type && iter->entityGuid == orderCopy.entityGuid)
					{
						foundIter = iter;
						break;
					}
				}

				if (foundIter != vehicleOrders.end())
				{
					foundIter->entityCount += orderCopy.entityCount;
					foundIter->price += orderCopy.price;
				}
				else if (orderCopy.type == EWarehouseOrderType::Buy)
				{
					vehicleOrders.push_back(orderCopy);
				}
				else
				{
					std::vector<SWarehouseOrder>::iterator insertIter = vehicleOrders.begin();
					for (; insertIter != vehicleOrders.end(); ++insertIter)
					{
						if (insertIter->type == EWarehouseOrderType::Buy)
						{
							break;
						}
					}
					vehicleOrders.insert(insertIter, orderCopy);
				}
			}

			SetPersistentValues(
				orderCopy.playerId,
				std::move(newValues),
				[this, requestId, orderCopy, cb = std::move(cb)](bool success) mutable
				{
					EWarehouseOrderResult result = EWarehouseOrderResult::Success;
					if (!success)
					{
						CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] free form error result[$$]", "AddOrder:SetPersistentValues", "failed");
						LogLocationError(orderCopy.playerId, orderCopy.locationId, orderCopy.vehicleId);
						result = EWarehouseOrderResult::Fail;
					}

					if (orderCopy.type == EWarehouseOrderType::Buy)
					{
						gEnv->pCargoSystem->SendCargoHintToPlayer(orderCopy.playerId, static_cast<EHintEventType::Enum>(54));
					}
					else if (orderCopy.type == EWarehouseOrderType::Sell)
					{
						gEnv->pCargoSystem->SendCargoHintToPlayer(orderCopy.playerId, static_cast<EHintEventType::Enum>(64));
					}

					DispatchCallback(requestId, [cb = std::move(cb), requestId, result]() mutable
					{
						cb(result, requestId);
					});
				});
		});

	return requestId;
}

uint64 CWarehouseManager::AddMissionOrder(SWarehouseOrder&& order, TOrderResultCallback&& cb)
{
	if (!order.IsMissionOrder())
	{
		CRY_ASSERT(order.IsMissionOrder());
		return INVALID_WAREHOUSE_REQUEST_ID;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		const char* pClassName = "UNKNOWN";
		if (IEntityClass* pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(order.entityGuid))
		{
			pClassName = pClass->GetName();
		}
		const std::string missionName = GetMissionName(order.playerId, order.missionGUID);
		const char* pPlayerName = "UNKNOWN";
		if (IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(order.playerId))
		{
			pPlayerName = pPlayer->GetName();
		}
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Creating a new $$ mission warehouse order for player $$[$$] at $$[$$] for $$[$$] for $$[$$].",
			SerializedEnumToString(order.type),
			pPlayerName,
			order.playerId,
			GetLocationName(order.locationId),
			order.locationId,
			missionName.c_str(),
			order.missionGUID,
			pClassName,
			order.entityGuid);
	}

	const uint64 requestId = AcquireNextRequestId();

	std::vector<SCreateEntityToInventoryRequest, TempAllocator<SCreateEntityToInventoryRequest>> creationRequests;
	SCreateEntityToInventoryRequest& createRequest = creationRequests.emplace_back();
	createRequest.entityClassGUID = order.entityGuid;
	createRequest.ownerId = order.playerId;
	createRequest.quantity = order.entityCount;
	createRequest.targetRank = InventoryUtils::GenerateRank();
	createRequest.pSnapshot = gEnv->pEntitySystem->CreateSnapshot();
	createRequest.pSnapshot->Set("smlc.missionItem", order.missionGUID);

	const STag missionItemTag = gEnv->pTagDatabase->GetTagFromFullName("Missions.Global.MissionItem");
	createRequest.tags.AddTag(missionItemTag);

	CigFunction<void(const SWarehouseOrder&, TOrderResultCallback&&)> addOrderFn = [this, requestId](const SWarehouseOrder& missionOrder, TOrderResultCallback&& callback)
	{
		std::vector<EntityId> playerIds = { missionOrder.playerId };
		AsyncQueryPlayerOrders(
			std::move(playerIds),
			[this, requestId, missionOrder, callback = std::move(callback)](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues) mutable
			{
				if (eRes != EWarehouseOrderResult::Success)
				{
					CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] free form error result[$$]", "AddMissionOrder:AsyncQueryPlayerOrders", static_cast<int32>(eRes));
					LogLocationError(missionOrder.playerId, missionOrder.locationId, missionOrder.vehicleId);
					callback(EWarehouseOrderResult::Fail, requestId);
					return;
				}

				TPlayerOrderEntries newValues;
				newValues.reserve(getValues.size());
				bool bFoundPlayer = false;
				std::pair<EntityId, TLocationOrdersMap>* pPlayerEntry = nullptr;
				for (const std::pair<const EntityId, TLocationOrdersMap>& entry : getValues)
				{
					newValues.emplace_back(entry.first, entry.second);
					if (entry.first == missionOrder.playerId)
					{
						bFoundPlayer = true;
						pPlayerEntry = &newValues.back();
					}
				}

				if (!bFoundPlayer)
				{
					TVehicleOrdersMap vehicleVec;
					vehicleVec.emplace(missionOrder.vehicleId, std::vector<SWarehouseOrder>{ missionOrder });
					TLocationOrdersMap locationMap;
					locationMap.emplace(missionOrder.locationId, std::move(vehicleVec));
					newValues.emplace_back(missionOrder.playerId, std::move(locationMap));
				}
				else
				{
					std::vector<SWarehouseOrder>& vehicleOrders = pPlayerEntry->second[missionOrder.locationId][missionOrder.vehicleId];
					std::vector<SWarehouseOrder>::iterator foundIter = vehicleOrders.end();
					for (std::vector<SWarehouseOrder>::iterator iter = vehicleOrders.begin(); iter != vehicleOrders.end(); ++iter)
					{
						if (iter->type == missionOrder.type
							&& iter->entityGuid == missionOrder.entityGuid
							&& iter->missionGiverGUID == missionOrder.missionGiverGUID
							&& iter->missionGUID == missionOrder.missionGUID)
						{
							foundIter = iter;
							break;
						}
					}

					if (foundIter != vehicleOrders.end())
					{
						foundIter->entityCount += missionOrder.entityCount;
					}
					else
					{
						vehicleOrders.push_back(missionOrder);
					}
				}

				SetPersistentValues(
					missionOrder.playerId,
					std::move(newValues),
					[requestId, missionOrder, callback = std::move(callback)](bool success) mutable
					{
						EWarehouseOrderResult result = EWarehouseOrderResult::Success;
						if (!success)
						{
							CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] free form error result[$$]", "AddOrder:SetPersistentValues", success);
							LogLocationError(missionOrder.playerId, missionOrder.locationId, missionOrder.vehicleId);
							result = EWarehouseOrderResult::Fail;
						}
						callback(result, requestId);
					});
			});
	};

	if (order.type == EWarehouseOrderType::Deliver)
	{
		addOrderFn(order, std::move(cb));
	}
	else
	{
		IInventoryContainerManager* pInventoryContainerManager = gEnv->pGame->GetIInventoryContainerManager();
		pInventoryContainerManager->AsyncCreateItems(
			order.playerId,
			order.GetInventoryId(),
			eastl::span<const SCreateEntityToInventoryRequest>(creationRequests.data(), creationRequests.size()),
			[requestId, orderCopy = order, cb = std::move(cb), addOrderFn](uint64, EInventoryContainerRequestResult createResult, std::vector<EntityId>&&) mutable
			{
				if (createResult != EInventoryContainerRequestResult::Success)
				{
					CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "[$$] free form error result[$$]", "AddMissionOrder:AsyncCreateItems", static_cast<int32>(createResult));
					LogLocationError(orderCopy.playerId, orderCopy.locationId, orderCopy.vehicleId);
					cb(EWarehouseOrderResult::Fail, requestId);
					return;
				}

				addOrderFn(orderCopy, std::move(cb));
			});
	}

	return requestId;
}

uint64 CWarehouseManager::BeginOrder(SWarehouseStatusQuery& query, TOrderResultCallback&& callback)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Server command called on [$$]", "Client");
		return INVALID_WAREHOUSE_REQUEST_ID;
	}

	uint64 requestId = AcquireNextRequestId();

	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	if (PlayerHasActiveOrder(query.playerId))
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Trying to [$$] an order when one is already in progress for this player.", "begin");
		LogLocationError(query.playerId, query.locationId, query.vehicleId);
		DispatchDeferredCallback(
			requestId,
			[cb = std::move(callback)](EWarehouseOrderResult) mutable
			{
				cb(EWarehouseOrderResult::Fail, INVALID_WAREHOUSE_REQUEST_ID);
			});
		return INVALID_WAREHOUSE_REQUEST_ID;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 1)
	{
		const IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(query.playerId);
		const char* szPlayerName = pPlayerEntity ? pPlayerEntity->GetName() : "UNKNOWN";
		const char* szLocationName = GetLocationName(query.locationId);
		const IEntityPtr pVehicleEntity = gEnv->pEntitySystem->GetEntityPtr(query.vehicleId);
		const char* szVehicleName = pVehicleEntity ? pVehicleEntity->GetName() : "UNKNOWN";
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Beginning warehouse order for player $$[$$] at $$[$$] for $$[$$].",
			szPlayerName,
			query.playerId,
			szLocationName,
			query.locationId,
			szVehicleName,
			query.vehicleId);
	}

	const EntityId playerId = query.playerId;
	SWarehouseStatusQuery queryCopy = query;
	std::vector<EntityId> playerIds = { query.playerId };

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, playerId, requestId, queryCopy, cb = std::move(callback)](EWarehouseOrderResult eResult, uint64, TPlayerOrdersMap&& playersOrders) mutable
		{
			if (eResult != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Failed to query order. requestId[$$]", requestId);
				DispatchCallback(
					requestId,
					[cb = std::move(cb), requestId]() mutable
					{
						cb(EWarehouseOrderResult::Fail, requestId);
					});
				return;
			}

			TPlayerOrdersMap::iterator playerIt = playersOrders.find(playerId);
			if (playerIt == playersOrders.end())
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "failed to find player id. requestId[$$]", requestId);
				DispatchCallback(
					requestId,
					[cb = std::move(cb), requestId]() mutable
					{
						cb(EWarehouseOrderResult::Fail, requestId);
					});
				return;
			}

			TLocationOrdersMap& locationOrders = playerIt->second;
			if (locationOrders.empty())
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Failed to find order for query. requestId[$$]", requestId);
				DispatchCallback(
					requestId,
					[cb = std::move(cb), requestId]() mutable
					{
						cb(EWarehouseOrderResult::Fail, requestId);
					});
				return;
			}

			const std::vector<SWarehouseOrder>* pFoundOrders = nullptr;
			for (std::pair<uint32, TVehicleOrdersMap>& locPair : locationOrders)
			{
				if (locPair.first != queryCopy.locationId)
				{
					continue;
				}

				for (std::pair<EntityId, std::vector<SWarehouseOrder>>& vehPair : locPair.second)
				{
					if (vehPair.first == INVALID_ENTITYID)
					{
						const std::vector<SWarehouseOrder>& missionOrders = vehPair.second;
						const EWarehouseOrderType firstType = missionOrders.front().type;
						if (firstType != EWarehouseOrderType::Pickup && firstType != EWarehouseOrderType::Deliver)
						{
							CIG_TRACE_ERROR(
								PROFILE_GAME_CARGO,
								"Invalid vehicle order query. invalid vehicle orders must be mission orders. type[$$] requestId[$$]",
								static_cast<int32>(firstType),
								requestId);
							DispatchCallback(
								requestId,
								[cb = std::move(cb), requestId]() mutable
								{
									cb(EWarehouseOrderResult::Fail, requestId);
								});
							return;
						}

						pFoundOrders = &missionOrders;
						break;
					}

					if (vehPair.first == queryCopy.vehicleId)
					{
						pFoundOrders = &vehPair.second;
						break;
					}
				}
				break;
			}

			if (pFoundOrders == nullptr)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Failed to find order for location query. requestId[$$]", requestId);
				DispatchCallback(
					requestId,
					[cb = std::move(cb), requestId]() mutable
					{
						cb(EWarehouseOrderResult::Fail, requestId);
					});
				return;
			}

			std::vector<SWarehouseOrder> orders(*pFoundOrders);
			const bool bIsAutoOrder = orders.front().IsAutoOrder();
			for (const SWarehouseOrder& order : orders)
			{
				if (order.IsAutoOrder() != bIsAutoOrder)
				{
					CIG_TRACE_ERROR(
						PROFILE_GAME_CARGO,
						"Beginning a mix of auto and non-auto orders, this is not allowed. requestId[$$]",
						requestId);
					DispatchCallback(
						requestId,
						[cb = std::move(cb), requestId]() mutable
						{
							cb(EWarehouseOrderResult::Fail, requestId);
						});
					return;
				}
			}

			if (bIsAutoOrder && gEnv->pEntitySystem->GetEntityPtr(queryCopy.vehicleId))
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Trying to [$$] and auto order with an unstowed ship.", "begin");
				LogLocationError(orders.front().playerId, orders.front().locationId, orders.front().vehicleId);
				DispatchDeferredCallback(
					requestId,
					[cb = std::move(cb), requestId](EWarehouseOrderResult) mutable
					{
						cb(EWarehouseOrderResult::Fail, requestId);
					});
				return;
			}

			gEnv->pCargoSystem->AsyncGetCargo_DGS(
				queryCopy.vehicleId,
				[this, requestId, queryCopy, orders = std::move(orders), cb = std::move(cb)](
					uint64,
					EInventoryContainerRequestResult,
					std::vector<EntityId>&&,
					std::vector<SInventoryContainerManagerData>&& containerDatas,
					ICargoSystem::TOcclusionMap&&,
					std::vector<EntityGraph::SPersistentEntityData>&&) mutable
				{
					SCargoAmount invCapacity;
					SCargoAmount invOccupancy;
					for (const SInventoryContainerManagerData& containerData : containerDatas)
					{
						invCapacity += containerData.capacity;
						invOccupancy += containerData.occupancy;
					}

					const SCargoAmount availableCapacity = invCapacity - invOccupancy;
					SCargoAmount requestedBuyAmount;
					SCargoAmount requestedSellAmount;

					bool bHasAutoOrder = false;
					std::vector<SWarehouseOrder>::iterator orderIt = orders.begin();
					while (orderIt != orders.end())
					{
						if (orderIt->IsAutoOrder())
						{
							bHasAutoOrder = true;
							if (orderIt->orderProgress == EWarehouseOrderProgress::kFinished)
							{
								++orderIt;
								continue;
							}
						}

						const SCargoAmount currentAvailableCapacity = availableCapacity - requestedSellAmount + requestedBuyAmount;
						const SCargoAmount currentOccupancy = invCapacity - currentAvailableCapacity;

						if (IsRemoveOrderType(orderIt->type) && orderIt->GetCargoAmountRemaining() <= currentOccupancy)
						{
							requestedSellAmount += orderIt->GetCargoAmountRemaining();
							++orderIt;
						}
						else if (IsAddOrderType(orderIt->type) && orderIt->GetCargoAmountRemaining() <= currentAvailableCapacity)
						{
							requestedBuyAmount += orderIt->GetCargoAmountRemaining();
							++orderIt;
						}
						else
						{
							orderIt = orders.erase(orderIt);
						}
					}

					SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
					SWarehousePlayerPackingStatus* pNewStatus = nullptr;
					if (bHasAutoOrder)
					{
						for (const SWarehouseOrder& order : orders)
						{
							if (order.orderProgress != EWarehouseOrderProgress::kFinished)
							{
								std::vector<SWarehouseOrder> autoOrderSingle = { order };
								pNewStatus = AddWarehouseStatus(autoOrderSingle, playerStatuses);
								break;
							}
						}
					}
					else if (!orders.empty())
					{
						pNewStatus = AddWarehouseStatus(orders, playerStatuses);
					}

					if (pNewStatus == nullptr)
					{
						CRY_ASSERT(pNewStatus);
						CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "AsyncGetCargo_DGS failed to get new status. requestId[$$]", requestId);
						DispatchCallback(
							requestId,
							[cb = std::move(cb), requestId]() mutable
							{
								cb(EWarehouseOrderResult::Fail, requestId);
							});
						return;
					}

					pNewStatus->orderStatus.vehicleId = queryCopy.vehicleId;
					pNewStatus->orderStatus.initialCurrentPackingCount = pNewStatus->orderStatus.CurrentOrder().packingNumEntitiesProcessed;
					pNewStatus->orderStatus.initialCurrentPackingAmount = pNewStatus->orderStatus.CurrentOrder().GetPackingProcessedAmount();

					InitializeNextOrder(*pNewStatus);

					DispatchCallback(
						requestId,
						[cb = std::move(cb), requestId]() mutable
						{
							cb(EWarehouseOrderResult::Success, requestId);
						});

					SCEvt_Warehouse_Order_Begin evtBegin;
					evtBegin.playerId = pNewStatus->orderStatus.GetPlayerId();
					evtBegin.locationId = pNewStatus->orderStatus.GetLocationId();
					evtBegin.vehicleId = pNewStatus->orderStatus.GetVehicleId();
					DispatchEvent(pNewStatus->orderStatus.GetPlayerId(), evtBegin);

					const IEntityPtr pVehicle = gEnv->pEntitySystem->GetEntityPtr(pNewStatus->orderStatus.GetVehicleId());
					if (pVehicle)
					{
						const IEntityClass* pVehicleClass = pVehicle->GetClass();
						if (pVehicleClass != nullptr)
						{
							ICIGSessionAnalytics* pAnalytics = gEnv->pGame->GetCIGSessionAnalytics();
							pAnalytics->OnWarehouseTransfer(
								pNewStatus->orderStatus.GetPlayerId(),
								pVehicleClass,
								pNewStatus->orderStatus.CurrentOrder().type);
						}
					}
				});
		});

	return requestId;
}

void CWarehouseManager::StopOrderStatus(const SWarehouseStatusQuery& query)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Server command called on [$$]", "Client");
		return;
	}

	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	SWarehousePlayerPackingStatus* pStatus = GetPlayerPackingStatus(query.playerId, playerStatuses);
	if (pStatus == nullptr)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Trying to [$$] an order not already in progress.", "stop");
		LogLocationError(query.playerId, query.locationId, query.vehicleId);
		return;
	}

	const EWarehouseStatusProgress progress = pStatus->orderStatus.GetStatusProgress();
	if (progress != EWarehouseStatusProgress::kProcessing && progress != EWarehouseStatusProgress::kInitializing)
	{
		CIG_TRACE_WARNING(PROFILE_GAME_CARGO, "Trying to stop an order that is finalizing. [$$]", "no-op");
		return;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 1)
	{
		const IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(query.playerId);
		const char* szPlayerName = pPlayerEntity ? pPlayerEntity->GetName() : "UNKNOWN";
		const char* szLocationName = GetLocationName(query.locationId);
		const IEntityPtr pVehicleEntity = gEnv->pEntitySystem->GetEntityPtr(query.vehicleId);
		const char* szVehicleName = pVehicleEntity ? pVehicleEntity->GetName() : "UNKNOWN";
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Stopping warehouse order for player $$[$$] at $$[$$] for $$[$$].",
			szPlayerName,
			query.playerId,
			szLocationName,
			query.locationId,
			szVehicleName,
			query.vehicleId);
	}

	SWarehouseOrder& currentOrder = pStatus->orderStatus.CurrentOrder();
	currentOrder.numEntitiesProcessed = currentOrder.packingNumEntitiesProcessed;
	currentOrder.orderProgress = (currentOrder.entityCount - currentOrder.numEntitiesProcessed > 0)
		? EWarehouseOrderProgress::kNone
		: EWarehouseOrderProgress::kFinished;

	SCEvt_Warehouse_Order_Stop evtStop;
	evtStop.status = pStatus->orderStatus;
	DispatchEvent(pStatus->orderStatus.GetPlayerId(), evtStop);

	UpdatePersistentProgress(pStatus->orderStatus, CigFunction<void(bool)>());
	RemoveWarehouseStatus(query.playerId, playerStatuses);
}

void CWarehouseManager::UpdateVehicleOrderEntityCount(const SWarehouseOrderQuery& query, int32 deltaAmount)
{
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		const char* szTypeName = SerializedMetaDataEnumLookupFromValue(
			static_cast<int64>(query.type),
			SSerializedMetaData<EWarehouseOrderType>::nameMap,
			8u);
		const IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(query.playerId);
		const char* szPlayerName = pPlayerEntity ? pPlayerEntity->GetName() : "UNKNOWN";
		const char* szLocationName = GetLocationName(query.locationId);
		const IEntityPtr pVehicleEntity = gEnv->pEntitySystem->GetEntityPtr(query.vehicleId);
		const char* szVehicleName = pVehicleEntity ? pVehicleEntity->GetName() : "UNKNOWN";
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Updating a $$ warehouse order for player $$[$$] at $$[$$] for $$[$$] from $$.",
			szTypeName,
			szPlayerName,
			query.playerId,
			szLocationName,
			query.locationId,
			szVehicleName,
			query.vehicleId,
			deltaAmount);
	}

	SWarehouseOrderQuery queryCopy = query;
	std::vector<EntityId> playerIds = { query.playerId };

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, queryCopy, deltaAmount](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues)
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] free form error result[$$] playerId[$$]",
					"UpdateVehicleOrderEntityCount:AsyncQueryPlayerOrders",
					static_cast<int32>(eRes),
					queryCopy.playerId);
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bFound = false;
			SWarehouseOrder* pUpdatedOrder = nullptr;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				if (playerPair.first != queryCopy.playerId)
				{
					continue;
				}

				for (std::pair<uint32, TVehicleOrdersMap>& locPair : playerPair.second)
				{
					if (bFound)
					{
						break;
					}

					if (locPair.first != queryCopy.locationId)
					{
						continue;
					}

					for (std::pair<EntityId, std::vector<SWarehouseOrder>>& vehPair : locPair.second)
					{
						if (bFound)
						{
							break;
						}

						if (vehPair.first != queryCopy.vehicleId)
						{
							continue;
						}

						for (SWarehouseOrder& order : vehPair.second)
						{
							if (order.entityGuid == queryCopy.entityGuid)
							{
								order.numEntitiesProcessed += deltaAmount;
								pUpdatedOrder = &order;
								bFound = true;
								if (order.numEntitiesProcessed > order.entityCount)
								{
									CIG_TRACE_ERROR(
										PROFILE_GAME_CARGO,
										"[$$] More item then needed has been processed by this order! This should never happen. player[$$]",
										"UpdateVehicleOrderEntityCount",
										queryCopy.playerId);
								}
								break;
							}
						}
					}
				}

				newValues.emplace_back(playerPair.first, playerPair.second);
				CRY_ASSERT(!newValues.empty());

				if (!bFound)
				{
					CIG_TRACE_ERROR(
						PROFILE_GAME_CARGO,
						"[$$] Updating status of order not in persistence! This should never happen. player[$$]",
						"UpdateVehicleOrderEntityCount",
						queryCopy.playerId);
					break;
				}

				if (pUpdatedOrder->numEntitiesProcessed >= pUpdatedOrder->entityCount)
				{
					if (IsRemoveOrderType(pUpdatedOrder->type))
					{
						IEntity* pPlayerEntity = gEnv->pEntitySystem->GetEntity(pUpdatedOrder->playerId);
						TComponentPtr<IWallet> pWallet = pPlayerEntity ? pPlayerEntity->QueryComponent<IWallet>() : TComponentPtr<IWallet>();
						if (pWallet)
						{
							const EntityId orderPlayerId = pUpdatedOrder->playerId;
							const uint32 orderLocationId = pUpdatedOrder->locationId;
							const EntityId orderVehicleId = pUpdatedOrder->vehicleId;
							const int64 priceDelta = static_cast<int64>(pUpdatedOrder->price);
							pWallet->AsyncUpdateCurrencyBalance(
								ECurrencyType::UEC,
								priceDelta,
								CryStringT<char>("CWarehouseManager::UpdateOrderStatuses"),
								SAnalyticsMetaData())
								.OnResolved(
									[orderPlayerId, orderLocationId, orderVehicleId](CigError&& error)
									{
										if (error.GetCode() != ECigErrorCode::OK)
										{
											CIG_TRACE_ERROR(
												PROFILE_GAME_CARGO,
												"[$$] Call failed",
												"ProcessSellBatch::AsyncUpdateCurrencyBalance");
											LogLocationError(orderPlayerId, orderLocationId, orderVehicleId);
										}
									});
						}
						else
						{
							CIG_TRACE_ERROR(
								PROFILE_GAME_CARGO,
								"[$$] No wallet for player id[$$]",
								"ProcessSellBatch::AsyncRemoveResourcesFromCargoGrids_DGS",
								pUpdatedOrder->playerId);
						}
					}

					std::vector<SWarehouseOrder>& targetOrders = newValues.back().second[queryCopy.locationId][queryCopy.vehicleId];
					for (std::vector<SWarehouseOrder>::iterator it = targetOrders.begin(); it != targetOrders.end(); ++it)
					{
						if (it->type == queryCopy.type && it->entityGuid == queryCopy.entityGuid)
						{
							targetOrders.erase(it);
							break;
						}
					}

					if (targetOrders.empty())
					{
						newValues.back().second.erase(queryCopy.locationId);
					}
				}

				SetPersistentValues(queryCopy.playerId, std::move(newValues), CigFunction<void(bool)>());
			}
		});
}

void CWarehouseManager::UpdateMissionOrderEntityCount(const SWarehouseMissionOrderQuery& query, int32 deltaAmount)
{
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		const char* szTypeName = SerializedMetaDataEnumLookupFromValue(
			static_cast<int64>(query.type),
			SSerializedMetaData<EWarehouseOrderType>::nameMap,
			8u);
		const IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(query.playerId);
		const char* szPlayerName = pPlayerEntity ? pPlayerEntity->GetName() : "UNKNOWN";
		const char* szLocationName = GetLocationName(query.locationId);
		const std::string missionName = GetMissionName(query.playerId, query.missionGuid);
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Updating a $$ mission warehouse order for player $$[$$] at $$[$$] for $$[$$] from $$.",
			szTypeName,
			szPlayerName,
			query.playerId,
			szLocationName,
			query.locationId,
			missionName.c_str(),
			query.missionGuid,
			deltaAmount);
	}

	SWarehouseMissionOrderQuery queryCopy = query;
	std::vector<EntityId> playerIds = { query.playerId };

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, queryCopy, deltaAmount](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues)
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] free form error result[$$] playerId[$$]",
					"UpdateMissionOrderEntityCount:AsyncQueryPlayerOrders",
					static_cast<int32>(eRes),
					queryCopy.playerId);
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bFound = false;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				if (playerPair.first == queryCopy.playerId)
				{
					for (std::pair<uint32, TVehicleOrdersMap>& locPair : playerPair.second)
					{
						if (locPair.first != queryCopy.locationId)
						{
							continue;
						}

						for (std::pair<EntityId, std::vector<SWarehouseOrder>>& vehPair : locPair.second)
						{
							if (vehPair.first != INVALID_ENTITYID)
							{
								continue;
							}

							for (SWarehouseOrder& order : vehPair.second)
							{
								if (IsMissionOrderForQuery(order, queryCopy))
								{
									order.numEntitiesProcessed += deltaAmount;
									bFound = true;
									if (order.numEntitiesProcessed == order.entityCount)
									{
										SCEvt_Warehouse_Mission_Order_Finished evt;
										evt.order = order;
										DispatchEvent(order.playerId, evt);
									}
									else
									{
										SCEvt_Warehouse_Mission_Order_Updated evt;
										evt.order = order;
										DispatchEvent(order.playerId, evt);
									}
									break;
								}
							}
						}
					}
				}

				newValues.emplace_back(playerPair.first, playerPair.second);
				CRY_ASSERT(!newValues.empty());

				if (!bFound)
				{
					DataCoreRecordRef<SMissionOrganizationDef> orgRecord(queryCopy.missionGiverGuid);
					const IDataCoreStructure* pRootStruct = orgRecord.GetRootStruct();
					const char* szOrgName = pRootStruct != nullptr ? pRootStruct->GetTypeName() : "Unknown";
					const char* szTypeName = SerializedMetaDataEnumLookupFromValue(
						static_cast<int64>(queryCopy.type),
						SSerializedMetaData<EWarehouseOrderType>::nameMap,
						8u);
					CIG_TRACE_ERROR(
						PROFILE_GAME_CARGO,
						"[$$] Updating status of order not in persistence! This should never happen. player[$$] locationId[$$] type[$$] entityGuid[$$] missionGiverGuid[$$:$$] missionGuid[$$]",
						"UpdateMissionOrderEntityCount",
						queryCopy.playerId,
						queryCopy.locationId,
						szTypeName,
						queryCopy.entityGuid,
						szOrgName,
						queryCopy.missionGiverGuid,
						queryCopy.missionGuid);
					break;
				}

				SetPersistentValues(queryCopy.playerId, std::move(newValues), CigFunction<void(bool)>());
			}
		});
}

void CWarehouseManager::UpdateMissionOrdersEntityCounts(SWarehouseMissionOrderQueryBatch&& queryBatch)
{
	std::vector<EntityId> playerIds;
	for (const SWarehouseMissionOrderQueryBatchItem& item : queryBatch.queries)
	{
		playerIds.push_back(item.playerId);
		if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
		{
			const char* szTypeName = SerializedMetaDataEnumLookupFromValue(
				static_cast<int64>(item.type),
				SSerializedMetaData<EWarehouseOrderType>::nameMap,
				8u);
			const IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(item.playerId);
			const char* szPlayerName = pPlayerEntity ? pPlayerEntity->GetName() : "UNKNOWN";
			const char* szLocationName = GetLocationName(queryBatch.locationId);
			const std::string missionName = GetMissionName(item.playerId, item.missionGuid);
			CIG_TRACE_NOTICE(
				PROFILE_GAME_CARGO,
				"[CargoSystem] Updating a $$ mission warehouse order for player $$[$$] at $$[$$] for $$[$$] from $$ as part of a batch.",
				szTypeName,
				szPlayerName,
				item.playerId,
				szLocationName,
				queryBatch.locationId,
				missionName.c_str(),
				item.missionGuid,
				item.deltaAmount);
		}
	}

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, batch = std::move(queryBatch)](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues) mutable
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] free form error result[$$]",
					"UpdateMissionOrdersEntityCounts:AsyncQueryPlayerOrders",
					static_cast<int32>(eRes));
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			const size_t initialQueryCount = batch.queries.size();
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				for (std::pair<uint32, TVehicleOrdersMap>& locPair : playerPair.second)
				{
					if (locPair.first != batch.locationId)
					{
						continue;
					}

					for (std::pair<EntityId, std::vector<SWarehouseOrder>>& vehPair : locPair.second)
					{
						if (vehPair.first != INVALID_ENTITYID)
						{
							continue;
						}

						for (SWarehouseOrder& order : vehPair.second)
						{
							std::vector<SWarehouseMissionOrderQueryBatchItem>::iterator foundIt = batch.queries.end();
							for (std::vector<SWarehouseMissionOrderQueryBatchItem>::iterator qIt = batch.queries.begin(); qIt != batch.queries.end(); ++qIt)
							{
								if (order.locationId == batch.locationId
									&& order.playerId == qIt->playerId
									&& order.entityGuid == qIt->entityGuid
									&& order.type == qIt->type
									&& order.missionGUID == qIt->missionGuid)
								{
									foundIt = qIt;
									break;
								}
							}

							if (foundIt != batch.queries.end())
							{
								order.numEntitiesProcessed += foundIt->deltaAmount;
								if (order.numEntitiesProcessed == order.entityCount)
								{
									SCEvt_Warehouse_Mission_Order_Finished evt;
									evt.order = order;
									DispatchEvent(order.playerId, evt);
								}
								else
								{
									SCEvt_Warehouse_Mission_Order_Updated evt;
									evt.order = order;
									DispatchEvent(order.playerId, evt);
								}

								batch.queries.erase(foundIt);
							}
						}
					}
				}

				newValues.emplace_back(playerPair.first, playerPair.second);
				CRY_ASSERT(!newValues.empty());
			}

			for (const SWarehouseMissionOrderQueryBatchItem& remaining : batch.queries)
			{
				DataCoreRecordRef<SMissionOrganizationDef> orgRecord(batch.missionGiverGuid);
				const IDataCoreStructure* pRootStruct = orgRecord.GetRootStruct();
				const char* szOrgName = pRootStruct != nullptr ? pRootStruct->GetTypeName() : "Unknown";
				const char* szTypeName = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(remaining.type),
					SSerializedMetaData<EWarehouseOrderType>::nameMap,
					8u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] Updating status of order not in persistence! This should never happen. player[$$] locationId[$$] type[$$] entityGuid[$$] missionGiverGuid[$$:$$] missionGuid[$$]",
					"UpdateMissionOrdersEntityCounts",
					remaining.playerId,
					batch.locationId,
					szTypeName,
					remaining.entityGuid,
					szOrgName,
					batch.missionGiverGuid,
					remaining.missionGuid);
			}

			if (batch.queries.size() < initialQueryCount)
			{
				UpsertDocumentOrderMap(std::move(newValues), CigFunction<void(bool)>());
			}
		});
}

void CWarehouseManager::CancelAllOrdersForStatus(const SWarehouseStatusQuery& query)
{
	if (query.playerId == INVALID_ENTITYID || query.locationId == 0 || query.vehicleId == INVALID_ENTITYID)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Query [$$]", "Invalid");
		LogLocationError(query.playerId, query.locationId, query.vehicleId);
		return;
	}

	{
		SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
		SWarehousePlayerPackingStatus* pStatus = GetPlayerPackingStatus(query.playerId, playerStatuses);
		if (pStatus != nullptr)
		{
			const EWarehouseStatusProgress progress = pStatus->orderStatus.GetStatusProgress();
			if (progress != EWarehouseStatusProgress::kProcessing && progress != EWarehouseStatusProgress::kInitializing)
			{
				CIG_TRACE_WARNING(PROFILE_GAME_CARGO, "Attempting to cancel order while finalizing. [$$]", "No-op");
				return;
			}

			RemoveWarehouseStatus(pStatus->orderStatus.GetPlayerId(), playerStatuses);
		}
	}

	RemoveAllOrdersForStatus(query);

	SCEvt_Warehouse_Order_Forfeit evtForfeit;
	evtForfeit.playerId = query.playerId;
	evtForfeit.locationId = query.locationId;
	evtForfeit.vehicleId = query.vehicleId;
	evtForfeit.type = EWarehouseForfeitType::forfeit;
	DispatchEvent(evtForfeit.playerId, evtForfeit);

	const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(query.playerId);
	if (pPlayer)
	{
		gEnv->pEntitySystem->QueueEventToEntity(pPlayer, evtForfeit);
	}
}

void CWarehouseManager::CancelCargoDeckOrders(EntityId playerId, bool bCancelAll, uint32 locationId)
{
	std::vector<EntityId> playerIds = { playerId };
	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, playerId, locationId, bCancelAll](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues)
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] player order query error result[$$] playerId[$$] location[$$] cancelAll{$$]",
					"CancelCargoDeckOrders:AsyncQueryPlayerOrders",
					static_cast<int32>(eRes),
					playerId,
					locationId,
					bCancelAll);
				return;
			}

			if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
			{
				const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
				const char* szPlayerName = pPlayer ? pPlayer->GetName() : "UNKNOWN";
				const char* szHasOrders = getValues.empty() ? "NO" : "YES";
				if (bCancelAll)
				{
					CIG_TRACE_NOTICE(
						PROFILE_GAME_CARGO,
						"[CargoSystem] Cancelling all warehouse cargo deck orders for player $$[$$] hasOrders[$$]",
						szPlayerName,
						playerId,
						szHasOrders);
				}
				else
				{
					const char* szLocationName = GetLocationName(locationId);
					CIG_TRACE_NOTICE(
						PROFILE_GAME_CARGO,
						"[CargoSystem] Cancelling warehouse cargo deck orders for player $$[$$] location $$[$$] hasOrders[$$]",
						szPlayerName,
						playerId,
						szLocationName,
						locationId,
						szHasOrders);
				}
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bModified = false;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				if (playerPair.first == playerId)
				{
					TLocationOrdersMap& locMap = playerPair.second;
					TLocationOrdersMap::iterator locIt = locMap.begin();
					if (locIt != locMap.end())
					{
						if (!bCancelAll)
						{
							while (locIt != locMap.end() && locIt->first != locationId)
							{
								++locIt;
							}
						}

						if (locIt != locMap.end())
						{
							TVehicleOrdersMap& vehMap = locIt->second;
							TVehicleOrdersMap::iterator vehIt = vehMap.begin();
							while (vehIt != vehMap.end())
							{
								std::vector<SWarehouseOrder>& orders = vehIt->second;
								std::vector<SWarehouseOrder>::iterator orderIt = orders.begin();
								while (orderIt != orders.end())
								{
									if (IsCargoDeckOrderType(orderIt->type))
									{
										LogWarehouseOrderDetail(*orderIt, "Cancelling order");
										orderIt = orders.erase(orderIt);
										bModified = true;
									}
									else
									{
										++orderIt;
									}
								}

								if (orders.empty())
								{
									vehIt = vehMap.erase(vehIt);
								}
								else
								{
									++vehIt;
								}
							}

							if (vehMap.empty())
							{
								locMap.erase(locIt);
							}
						}
					}
				}

				newValues.emplace_back(playerPair.first, playerPair.second);
				if (!bModified)
				{
					return;
				}

				SetPersistentValues(playerId, std::move(newValues), CigFunction<void(bool)>());
			}

			const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
			if (pPlayer)
			{
				SCEvt_Warehouse_Order_Forfeit evtForfeit;
				evtForfeit.playerId = playerId;
				evtForfeit.locationId = 0;
				evtForfeit.vehicleId = INVALID_ENTITYID;
				evtForfeit.type = EWarehouseForfeitType::forfeit;
				gEnv->pEntitySystem->QueueEventToEntity(pPlayer, evtForfeit);
			}
		});
}

void CWarehouseManager::CancelAllOrdersForPlayerLocation(EntityId playerId, uint32 locationId)
{
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		const char* szLocationName = "UNKNOWN";
		if (IGameFramework* pGameFramework = gEnv->pGame->GetIGameFramework())
		{
			if (ISolarSystem* pSolarSystem = pGameFramework->GetISolarSystem())
			{
				szLocationName = pSolarSystem->GetLocationName(locationId);
			}
		}
		const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
		const char* szPlayerName = pPlayer ? pPlayer->GetName() : "UNKNOWN";
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Canceling all warehouse order for player $$[$$] at $$[$$]",
			szPlayerName,
			playerId,
			szLocationName,
			locationId);
	}

	std::vector<EntityId> playerIds = { playerId };
	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, playerId, locationId](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues)
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] free form error result[$$] playerId[$$]",
					"CancelAllOrdersForPlayerLocation:AsyncQueryPlayerOrders",
					static_cast<int32>(eRes),
					playerId);
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bFound = false;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				if (playerPair.first == playerId)
				{
					TLocationOrdersMap& locMap = playerPair.second;
					for (TLocationOrdersMap::iterator locIt = locMap.begin(); locIt != locMap.end(); ++locIt)
					{
						if (locIt->first == locationId)
						{
							bFound = true;
							locMap.erase(locIt);
							break;
						}
					}
				}

				newValues.emplace_back(playerPair.first, playerPair.second);
				if (!bFound)
				{
					const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
					const char* szPlayerName = pPlayer ? pPlayer->GetName() : "UNKNOWN";
					CIG_TRACE_ERROR(
						PROFILE_GAME_CARGO,
						"[$$] Cancelling location orders not in persistence! This should never happen. player[$$:$$] location[$$]",
						"CancelAllOrdersForPlayerLocation",
						szPlayerName,
						playerId,
						locationId);
					return;
				}

				SetPersistentValues(playerId, std::move(newValues), CigFunction<void(bool)>());
			}

			const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
			if (pPlayer)
			{
				SCEvt_Warehouse_Order_Forfeit evtForfeit;
				evtForfeit.playerId = playerId;
				evtForfeit.locationId = 0;
				evtForfeit.vehicleId = INVALID_ENTITYID;
				evtForfeit.type = EWarehouseForfeitType::forfeit;
				gEnv->pEntitySystem->QueueEventToEntity(pPlayer, evtForfeit);
			}
		});
}

SWarehousePlayerPackingStatus* CWarehouseManager::AddWarehouseStatus(
	std::vector<SWarehouseOrder>& orders,
	SWriteLockedValue<TPlayerPackingStatuses>& playerStatuses)
{
	CRY_ASSERT(!orders.empty());

	SWarehousePlayerPackingStatus newStatus;
	newStatus.orderStatus = SWarehouseOrderStatus(orders);

	const EntityId playerId = newStatus.orderStatus.GetPlayerId();
	SWarehousePlayerPackingStatus* pExistingStatus = GetPlayerPackingStatus(playerId, playerStatuses);
	if (pExistingStatus != nullptr)
	{
		CIG_TRACE_ERROR(
			PROFILE_GAME_CARGO,
			"Trying to create a new status for a player that already has a packing status. [$$]",
			playerId);
		return pExistingStatus;
	}

	playerStatuses->emplace_back(std::move(newStatus));
	return &playerStatuses->back();
}

void CWarehouseManager::RemoveWarehouseStatus(
	EntityId playerId,
	SWriteLockedValue<TPlayerPackingStatuses>& playerStatuses)
{
	TPlayerPackingStatuses::iterator it = playerStatuses->begin();
	for (; it != playerStatuses->end(); ++it)
	{
		if (it->orderStatus.GetPlayerId() == playerId)
		{
			break;
		}
	}

	if (it == playerStatuses->end())
	{
		CIG_TRACE_ERROR(
			PROFILE_GAME_CARGO,
			"Trying to remove invalid warehouse status, [$$]",
			playerId);
		return;
	}

	playerStatuses->erase(it);
}

void CWarehouseManager::ClearMissionOrderInventory(SWarehouseOrder& order)
{
	const SInventoryId inventoryId = order.GetInventoryId();
	serviceprotocol::pagination::SPaginationArguments pageRequest;

	SInventoryEntityQuery query;
	query.m_page = pageRequest;
	query.m_orderBy = 0;
	query.m_inventoryId = inventoryId;
	query.m_queryType = EInventoryQueryType::QUERY_INVENTORY;
	query.bIncludeSnapshot = true;

	IInventoryContainerManager* pInventoryContainerManager = gEnv->pGame->GetIInventoryContainerManager();
	SWarehouseOrder orderCopy = order;
	pInventoryContainerManager->AsyncQueryInventory(
		inventoryId,
		query,
		[orderCopy](
			uint64,
			EInventoryContainerRequestResult result,
			serviceprotocol::pagination::SPaginationInfo&&,
			SInventoryQueryResult&& response) mutable
		{
			if (result != EInventoryContainerRequestResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] Call failed result[$$]",
					"ClearMissionOrderInventory::AsyncQueryInventory",
					"fail");
				LogMissionError(orderCopy.playerId, orderCopy.locationId, orderCopy.missionGUID);
				return;
			}

			int64 entityCount = orderCopy.entityCount - orderCopy.numEntitiesProcessed;
			SDeleteItemRequest deletionRequest;
			deletionRequest.inventoryId = orderCopy.GetInventoryId();

			const uint32 classGUIDCrc = CCrc32::Compute(&orderCopy.entityGuid, sizeof(CryGUID));
			for (EntityGraph::SEntityNode* pNode : response.inventory.inventoryStowedAggregateRoots)
			{
				if (entityCount <= 0)
				{
					break;
				}

				CryGUID missionId;
				if (pNode->snapshot != nullptr && pNode->snapshot->Has("smlc.missionItem"))
				{
					pNode->snapshot->Get("smlc.missionItem", missionId);
				}

				if (pNode->entityData.m_classGUIDCrc == classGUIDCrc && missionId == orderCopy.missionGUID)
				{
					int32 removalAmount = static_cast<int32>(pNode->entityData.m_stackSize);
					deletionRequest.deleteParams.emplace_back(
						pNode->entityData.m_entityGEID,
						orderCopy.entityGuid,
						removalAmount,
						orderCopy.playerId);
					entityCount -= pNode->entityData.m_stackSize;
				}
			}

			CRY_ASSERT(entityCount == 0);

			IInventoryContainerManager* pContainerManager = gEnv->pGame->GetIInventoryContainerManager();
			const uint64 deleteReqId = pContainerManager->AsyncDeleteItems(
				deletionRequest,
				[orderCopy](uint64, EInventoryContainerRequestResult deleteResult)
				{
					if (deleteResult != EInventoryContainerRequestResult::Success)
					{
						CIG_TRACE_ERROR(
							PROFILE_GAME_CARGO,
							"[$$] Call failed result[$$]",
							"ClearMissionOrderInventory::AsyncDeleteItems",
							"fail");
						LogMissionError(orderCopy.playerId, orderCopy.locationId, orderCopy.missionGUID);
					}
				});

			if (deleteReqId == INVALID_WAREHOUSE_REQUEST_ID)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] Call failed result[$$]",
					"ClearMissionOrderInventory::AsyncQueryInventory",
					"fail");
				LogMissionError(orderCopy.playerId, orderCopy.locationId, orderCopy.missionGUID);
			}
		},
		PROFILE_GAME_CARGO);
}

void CWarehouseManager::CancelMissionOrder(const SWarehouseMissionOrderQuery& query, TOrderResultCallback&& cb)
{
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		const char* szTypeName = SerializedMetaDataEnumLookupFromValue(
			static_cast<int64>(query.type),
			SSerializedMetaData<EWarehouseOrderType>::nameMap,
			8u);
		const IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(query.playerId);
		const char* szPlayerName = pPlayerEntity ? pPlayerEntity->GetName() : "UNKNOWN";
		const char* szLocationName = GetLocationName(query.locationId);
		const std::string missionName = GetMissionName(query.playerId, query.missionGuid);
		const IEntityClass* pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(query.entityGuid);
		const char* szClassName = pClass != nullptr ? pClass->GetName() : "UNKNOWN";
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Canceling a $$ mission warehouse order for player $$[$$] at $$[$$] for $$[$$] for $$[$$].",
			szTypeName,
			szPlayerName,
			query.playerId,
			szLocationName,
			query.locationId,
			missionName.c_str(),
			query.missionGuid,
			szClassName,
			query.entityGuid);
	}

	const uint64 requestId = AcquireNextRequestId();
	SWarehouseMissionOrderQuery queryCopy = query;
	std::vector<EntityId> playerIds = { query.playerId };

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, queryCopy, requestId, cb = std::move(cb)](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues) mutable
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] Order query error result[$$]",
					"CancelMissionOrder::AsyncQueryPlayerOrders",
					static_cast<int32>(eRes));
				LogLocationError(queryCopy.playerId, queryCopy.locationId, INVALID_ENTITYID);
				if (cb)
				{
					cb(EWarehouseOrderResult::Fail, requestId);
				}
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bFoundPlayer = false;
			TPlayerOrderEntry* pPlayerEntry = nullptr;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				newValues.emplace_back(playerPair.first, playerPair.second);
				if (playerPair.first == queryCopy.playerId)
				{
					bFoundPlayer = true;
					pPlayerEntry = &newValues.back();
				}
			}

			if (bFoundPlayer)
			{
				TVehicleOrdersMap& vehMap = pPlayerEntry->second[queryCopy.locationId];
				TVehicleOrdersMap::iterator vehIt = vehMap.begin();
				if (vehIt == vehMap.end() || vehIt->first != INVALID_ENTITYID)
				{
					CIG_TRACE_ERROR(
						PROFILE_GAME_CARGO,
						"[$$] not found in the TWarehouseVehicleOrderMap",
						INVALID_ENTITYID);
				}
				else
				{
					std::vector<SWarehouseOrder>& orders = vehIt->second;
					std::vector<SWarehouseOrder>::iterator orderIt = orders.begin();
					for (; orderIt != orders.end(); ++orderIt)
					{
						if (orderIt->IsMissionOrder()
							&& orderIt->type == queryCopy.type
							&& orderIt->entityGuid == queryCopy.entityGuid
							&& orderIt->missionGUID == queryCopy.missionGuid)
						{
							break;
						}
					}

					if (orderIt != orders.end())
					{
						ClearMissionOrderInventory(*orderIt);
						orders.erase(orderIt);
						if (orders.empty())
						{
							pPlayerEntry->second.erase(queryCopy.locationId);
						}
					}
				}

				SetPersistentValues(
					queryCopy.playerId,
					std::move(newValues),
					[requestId, cb = std::move(cb)](bool success) mutable
					{
						if (cb)
						{
							cb(success ? EWarehouseOrderResult::Success : EWarehouseOrderResult::Fail, requestId);
						}
					});
			}
		});
}

void CWarehouseManager::CancelAllMissionOrders(const SWarehouseMultiMissionOrderQuery& query, TOrderResultCallback&& cb)
{
	const uint64 requestId = AcquireNextRequestId();
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Server command called on [$$]", "Client");
		if (cb)
		{
			cb(EWarehouseOrderResult::Fail, requestId);
		}
		return;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		const char* szTypeName = SerializedMetaDataEnumLookupFromValue(
			static_cast<int64>(query.type),
			SSerializedMetaData<EWarehouseOrderType>::nameMap,
			8u);
		const char* szPlayerName = GetEntityName(query.playerId);
		const std::string missionName = GetMissionName(query.playerId, query.missionGuid);
		const char* szClassName = GetClassName(query.entityGuid);
		for (const uint32& locId : query.locationIds)
		{
			const char* szLocationName = GetLocationName(locId);
			CIG_TRACE_NOTICE(
				PROFILE_GAME_CARGO,
				"Canceling all $$ mission warehouse order for player $$[$$] at $$[$$] for $$[$$] for $$[$$].",
				szTypeName,
				szPlayerName,
				query.playerId,
				szLocationName,
				locId,
				missionName.c_str(),
				query.missionGuid,
				szClassName,
				query.entityGuid);
		}
	}

	SWarehouseMultiMissionOrderQuery queryCopy = query;
	std::vector<EntityId> playerIds = { query.playerId };

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, queryCopy, requestId, cb = std::move(cb)](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues) mutable
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] Order query error result[$$]",
					"CancelMissionOrder::AsyncQueryPlayerOrders",
					static_cast<int32>(eRes));
				for (uint32 locId : queryCopy.locationIds)
				{
					LogLocationError(queryCopy.playerId, locId, INVALID_ENTITYID);
				}
				if (cb)
				{
					cb(EWarehouseOrderResult::Fail, requestId);
				}
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bFoundPlayer = false;
			TPlayerOrderEntry* pPlayerEntry = nullptr;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				newValues.emplace_back(playerPair.first, playerPair.second);
				if (playerPair.first == queryCopy.playerId)
				{
					bFoundPlayer = true;
					pPlayerEntry = &newValues.back();
				}
			}

			if (bFoundPlayer)
			{
				for (const uint32& locId : queryCopy.locationIds)
				{
					TVehicleOrdersMap& vehMap = pPlayerEntry->second[locId];
					TVehicleOrdersMap::iterator vehIt = vehMap.begin();
					if (vehIt == vehMap.end() || vehIt->first != INVALID_ENTITYID)
					{
						CIG_TRACE_ERROR(
							PROFILE_GAME_CARGO,
							"[$$] not found in the TWarehouseVehicleOrderMap",
							INVALID_ENTITYID);
					}
					else
					{
						std::vector<SWarehouseOrder>& orders = vehIt->second;
						for (int32 idx = static_cast<int32>(orders.size()) - 1; idx >= 0; --idx)
						{
							if (orders[idx].IsMissionOrder() && orders[idx].missionGUID == queryCopy.missionGuid)
							{
								if (orders[idx].type != EWarehouseOrderType::Deliver)
								{
									ClearMissionOrderInventory(orders[idx]);
								}
								orders.erase(orders.begin() + idx);
							}
						}

						if (orders.empty())
						{
							pPlayerEntry->second.erase(locId);
						}
					}
				}

				SetPersistentValues(
					queryCopy.playerId,
					std::move(newValues),
					[requestId, cb = std::move(cb)](bool success) mutable
					{
						if (cb)
						{
							cb(success ? EWarehouseOrderResult::Success : EWarehouseOrderResult::Fail, requestId);
						}
					});
			}
		});
}

void CWarehouseManager::CancelAllMissionOrders(const SWarehouseMissionAllOrdersQuery& query, TOrderResultCallback&& cb)
{
	const uint64 requestId = AcquireNextRequestId();
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Server command called on [$$]", "Client");
		if (cb)
		{
			cb(EWarehouseOrderResult::Fail, requestId);
		}
		return;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		const char* szPlayerName = GetEntityName(query.playerId);
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"Canceling $$ mission warehouse order for player $$[$$].",
			static_cast<int32>(query.missionGUIDs.size()),
			szPlayerName,
			query.playerId);
	}

	const EntityId playerId = query.playerId;
	std::vector<CryGUID> missionGUIDs = query.missionGUIDs;
	std::vector<EntityId> playerIds = { query.playerId };

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, playerId, missionGUIDs = std::move(missionGUIDs), requestId, cb = std::move(cb)](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues) mutable
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] Order query error result[$$]",
					"CancelMissionOrder::AsyncQueryPlayerOrders",
					static_cast<int32>(eRes));
				if (cb)
				{
					cb(EWarehouseOrderResult::Fail, requestId);
				}
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bFoundPlayer = false;
			TPlayerOrderEntry* pPlayerEntry = nullptr;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				newValues.emplace_back(playerPair.first, playerPair.second);
				if (playerPair.first == playerId)
				{
					bFoundPlayer = true;
					pPlayerEntry = &newValues.back();
				}
			}

			if (bFoundPlayer)
			{
				TLocationOrdersMap& locMap = pPlayerEntry->second;
				TLocationOrdersMap::iterator locIt = locMap.begin();
				while (locIt != locMap.end())
				{
					TVehicleOrdersMap& vehMap = locIt->second;
					TVehicleOrdersMap::iterator vehIt = vehMap.begin();
					if (vehIt == vehMap.end() || vehIt->first != INVALID_ENTITYID)
					{
						CIG_TRACE_ERROR(
							PROFILE_GAME_CARGO,
							"[$$] not found in the TWarehouseVehicleOrderMap",
							INVALID_ENTITYID);
					}
					else
					{
						std::vector<SWarehouseOrder>& orders = vehIt->second;
						for (int32 idx = static_cast<int32>(orders.size()) - 1; idx >= 0; --idx)
						{
							if (orders[idx].IsMissionOrder())
							{
								bool bMatchesMission = false;
								for (const CryGUID& guid : missionGUIDs)
								{
									if (guid == orders[idx].missionGUID)
									{
										bMatchesMission = true;
										break;
									}
								}

								if (bMatchesMission)
								{
									if (orders[idx].type != EWarehouseOrderType::Deliver)
									{
										ClearMissionOrderInventory(orders[idx]);
									}
									orders.erase(orders.begin() + idx);
								}
							}
						}

						if (orders.empty())
						{
							vehMap.erase(vehIt);
						}
					}

					if (vehMap.empty())
					{
						locIt = locMap.erase(locIt);
					}
					else
					{
						++locIt;
					}
				}

				SetPersistentValues(
					playerId,
					std::move(newValues),
					[requestId, cb = std::move(cb)](bool success) mutable
					{
						if (cb)
						{
							cb(success ? EWarehouseOrderResult::Success : EWarehouseOrderResult::Fail, requestId);
						}
					});
			}
		});
}

void CWarehouseManager::RemoveOrder(const SWarehouseOrderQuery& query)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Server command called on [$$]", "Client");
		return;
	}

	if (query.playerId == INVALID_ENTITYID
		|| query.locationId == 0
		|| query.vehicleId == INVALID_ENTITYID
		|| query.type == EWarehouseOrderType::UNDEFINED
		|| query.entityGuid == CryGUID::Null())
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Query [$$]", "Invalid");
		LogLocationError(query.playerId, query.locationId, query.vehicleId);
		return;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 1)
	{
		const char* szTypeName = SerializedMetaDataEnumLookupFromValue(
			static_cast<int64>(query.type),
			SSerializedMetaData<EWarehouseOrderType>::nameMap,
			8u);
		const IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(query.playerId);
		const char* szPlayerName = pPlayerEntity ? pPlayerEntity->GetName() : "UNKNOWN";
		const char* szLocationName = GetLocationName(query.locationId);
		const IEntityPtr pVehicleEntity = gEnv->pEntitySystem->GetEntityPtr(query.vehicleId);
		const char* szVehicleName = pVehicleEntity ? pVehicleEntity->GetName() : "UNKNOWN";
		const IEntityClass* pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(query.entityGuid);
		const char* szClassName = pClass != nullptr ? pClass->GetName() : "UNKNOWN";
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Removing a $$ warehouse order for player $$[$$] at $$[$$] for $$[$$] for $$[$$].",
			szTypeName,
			szPlayerName,
			query.playerId,
			szLocationName,
			query.locationId,
			szVehicleName,
			query.vehicleId,
			szClassName,
			query.entityGuid);
	}

	SWarehouseOrderQuery queryCopy = query;
	std::vector<EntityId> playerIds = { query.playerId };

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, queryCopy](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues)
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] free form error result[$$]",
					"RemoveOrder::AsyncQueryPlayerOrders",
					static_cast<int32>(eRes));
				LogLocationError(queryCopy.playerId, queryCopy.locationId, queryCopy.vehicleId);
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bFoundPlayer = false;
			TPlayerOrderEntry* pPlayerEntry = nullptr;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				newValues.emplace_back(playerPair.first, playerPair.second);
				if (playerPair.first == queryCopy.playerId)
				{
					bFoundPlayer = true;
					pPlayerEntry = &newValues.back();
				}
			}

			if (bFoundPlayer)
			{
				TVehicleOrdersMap& vehMap = pPlayerEntry->second[queryCopy.locationId];
				std::vector<SWarehouseOrder>& orders = vehMap[queryCopy.vehicleId];
				std::vector<SWarehouseOrder>::iterator it = orders.begin();
				for (; it != orders.end(); ++it)
				{
					if (it->type == queryCopy.type && it->entityGuid == queryCopy.entityGuid)
					{
						break;
					}
				}

				if (it != orders.end())
				{
					orders.erase(it);
					if (orders.empty())
					{
						vehMap.erase(queryCopy.vehicleId);
						if (vehMap.empty())
						{
							pPlayerEntry->second.erase(queryCopy.locationId);
						}
					}

					SetPersistentValues(queryCopy.playerId, std::move(newValues), CigFunction<void(bool)>());
				}
			}
		});
}

void CWarehouseManager::RemoveAllOrdersForStatus(const SWarehouseStatusQuery& query)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Server command called on [$$]", "Client");
		return;
	}

	if (query.playerId == INVALID_ENTITYID || query.locationId == 0 || query.vehicleId == INVALID_ENTITYID)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Query [$$]", "Invalid");
		LogLocationError(query.playerId, query.locationId, query.vehicleId);
		return;
	}

	SWarehouseStatusQuery queryCopy = query;
	std::vector<EntityId> playerIds = { query.playerId };

	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, queryCopy](EWarehouseOrderResult eRes, uint64, TPlayerOrdersMap&& getValues)
		{
			if (eRes != EWarehouseOrderResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] free form error result[$$]",
					"RemoveAllOrdersForStatus::AsyncQueryPlayerOrders",
					static_cast<int32>(eRes));
				LogLocationError(queryCopy.playerId, queryCopy.locationId, queryCopy.vehicleId);
				return;
			}

			TPlayerOrderEntries newValues;
			newValues.reserve(getValues.size());

			bool bFoundPlayer = false;
			TPlayerOrderEntry* pPlayerEntry = nullptr;
			for (std::pair<const EntityId, TLocationOrdersMap>& playerPair : getValues)
			{
				newValues.emplace_back(playerPair.first, playerPair.second);
				if (playerPair.first == queryCopy.playerId)
				{
					bFoundPlayer = true;
					pPlayerEntry = &newValues.back();
				}
			}

			if (!bFoundPlayer)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] Couldn't find status to remove",
					"RemoveAllOrdersForStatus::AsyncQueryPlayerOrders");
				LogLocationError(queryCopy.playerId, queryCopy.locationId, queryCopy.vehicleId);
				return;
			}

			TVehicleOrdersMap& vehMap = pPlayerEntry->second[queryCopy.locationId];
			vehMap.erase(queryCopy.vehicleId);
			if (pPlayerEntry->second[queryCopy.locationId].empty())
			{
				pPlayerEntry->second.erase(queryCopy.locationId);
			}

			SetPersistentValues(queryCopy.playerId, std::move(newValues), CigFunction<void(bool)>());
		});
}

void CWarehouseManager::InitializeNextOrder(SWarehousePlayerPackingStatus& playerStatus)
{
	if (playerStatus.orderStatus.CurrentOrder().type == EWarehouseOrderType::AutomatedSell)
	{
		playerStatus.orderStatus.CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
		return;
	}

	if (!playerStatus.orderStatus.TryUpdateCurrentOrderIdx())
	{
		return;
	}

	playerStatus.orderStatus.CurrentOrder().orderProgress = EWarehouseOrderProgress::kInitializing;
	const EntityId playerId = playerStatus.orderStatus.GetPlayerId();
	SWarehouseOrderStatus statusCopy = playerStatus.orderStatus;

	const uint64 reqId = gEnv->pCargoSystem->AsyncGetTotalCargoCapacityAndOccupancy(
		playerStatus.orderStatus.GetVehicleId(),
		[this, playerId, statusCopy](
			uint64,
			ECargoQueryCapacityResult capacityAndOccupancyQueryResult,
			const SCargoAmount&,
			const SCargoAmount&,
			const SCargoAmount&,
			std::vector<EntityGraph::SPersistentEntityData>&&,
			std::vector<SGridCapacityAndOccupancy>&& gridCapacitiesAndOccupancies) mutable
		{
			if (capacityAndOccupancyQueryResult != ECargoQueryCapacityResult::Success)
			{
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(capacityAndOccupancyQueryResult),
					SSerializedMetaData<ECargoQueryCapacityResult>::nameMap,
					9u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] failed result, [$$]",
					"CWarehouseManager::InitializeNextOrder::AsyncGetTotalCargoCapacityAndOccupancy",
					szResult);
				return;
			}

			SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
			SWarehousePlayerPackingStatus* pStatus = GetPlayerPackingStatus(playerId, playerStatuses);
			if (pStatus == nullptr)
			{
				CIG_TRACE_WARNING(
					PROFILE_GAME_CARGO,
					"[$$] status removed before finishing initialization",
					"CWarehouseManager::InitializeNextOrder::AsyncGetTotalCargoCapacityAndOccupancy");
				return;
			}

			const EWarehouseOrderType currentType = pStatus->orderStatus.CurrentOrder().type;
			if (IsAddOrderType(currentType))
			{
				if (currentType == EWarehouseOrderType::Repack)
				{
					InitializeRepackOrder(*pStatus, std::move(gridCapacitiesAndOccupancies));
				}
				else
				{
					InitializeBuyOrder(*pStatus, std::move(gridCapacitiesAndOccupancies));
				}
			}
			else if (currentType == EWarehouseOrderType::Sell || currentType == EWarehouseOrderType::Deliver)
			{
				InitializeSellOrder(*pStatus, std::move(gridCapacitiesAndOccupancies));
			}
		});

	if (reqId == INVALID_WAREHOUSE_REQUEST_ID)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "call failed [$$]", "AsyncGetTotalCargoCapacityAndOccupancy");
		const SWarehouseStatusQuery errQuery(playerStatus.orderStatus);
		LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
	}
}

void CWarehouseManager::InitializeBuyOrder(
	SWarehousePlayerPackingStatus& packingStatus,
	std::vector<SGridCapacityAndOccupancy>&& gridCapacitiesAndOccupancies)
{
	std::vector<ICargoSystem::SResourceQuantityEntry> resourceEntries;
	ICargoSystem::SResourceQuantityEntry entry;
	entry.quantity = SCargoAmount(SMicroCargoUnit(0));

	SWarehouseOrder& currentOrder = packingStatus.orderStatus.CurrentOrder();
	const int32 remainingEntityCount = currentOrder.entityCount - currentOrder.numEntitiesProcessed;
	if (remainingEntityCount <= 0)
	{
		CIG_TRACE_ERROR(
			PROFILE_GAME_CARGO,
			"Cargo initialize buy order failed due to invalid order entity count: [$$]",
			remainingEntityCount);
		LogWarehouseOrderDetail(currentOrder, "Buy order initialization failed");
		StopOrderStatus(SWarehouseStatusQuery(packingStatus.orderStatus));
		return;
	}

	resourceEntries.emplace_back(entry);
	packingStatus.packingPlan = SWarehousePackingPlan();

	const IEntityPtr pParent = gEnv->pEntitySystem->GetEntityPtr(packingStatus.orderStatus.GetVehicleId());
	const IEntityClass* pParentClass = pParent ? pParent->GetClass() : nullptr;
	const ECargoPackingResult initResult = CargoPacking::InitializePackingPlanFromGridAndOccupancyVec(
		packingStatus.orderStatus.GetVehicleId(),
		pParentClass,
		CargoPacking::ePIF_GenerateFreeSpaces,
		gridCapacitiesAndOccupancies,
		packingStatus.packingPlan.currentPackingPlan);
	if (initResult != ECargoPackingResult::Success)
	{
		const char* szResult = SerializedMetaDataEnumLookupFromValue(
			static_cast<int64>(initResult),
			SSerializedMetaData<ECargoPackingResult>::nameMap,
			17u);
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Cargo initialize packing failed. [$$]", szResult);
		const SWarehouseStatusQuery errQuery(packingStatus.orderStatus);
		LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
		StopOrderStatus(SWarehouseStatusQuery(packingStatus.orderStatus));
		return;
	}

	ContainerPacking::SItem outItem;
	std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> packingItems;
	ContainerPacking::CreatePackingItem(
		packingStatus.orderStatus.GetPlayerId(),
		currentOrder.entityGuid,
		remainingEntityCount,
		outItem);
	packingItems.push_back(outItem);

	const ECargoPackingResult packResult = CargoPacking::GenerateCargoPackingPlan(
		packingItems,
		packingStatus.packingPlan.currentPackingPlan);
	if (packResult != ECargoPackingResult::Success)
	{
		const char* szResult = SerializedMetaDataEnumLookupFromValue(
			static_cast<int64>(packResult),
			SSerializedMetaData<ECargoPackingResult>::nameMap,
			17u);
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Cargo packing failed. [$$]", szResult);
		const SWarehouseStatusQuery errQuery(packingStatus.orderStatus);
		LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
		StopOrderStatus(SWarehouseStatusQuery(packingStatus.orderStatus));
		return;
	}

	UpdateTotalStatusTime(packingStatus);
	currentOrder.orderProgress = EWarehouseOrderProgress::kNone;
}

void CWarehouseManager::InitializeSellOrder(
	SWarehousePlayerPackingStatus& playerStatus,
	std::vector<SGridCapacityAndOccupancy>&& gridCapacitiesAndOccupancies)
{
	const EntityId vehicleId = playerStatus.orderStatus.GetVehicleId();
	const EntityId playerId = playerStatus.orderStatus.GetPlayerId();

	gEnv->pCargoSystem->AsyncGetCargo_DGS(
		vehicleId,
		[this, playerId, gridCapacitiesAndOccupancies = std::move(gridCapacitiesAndOccupancies)](
			uint64,
			EInventoryContainerRequestResult queryCargoResult,
			std::vector<EntityId>&&,
			std::vector<SInventoryContainerManagerData>&& rrCargo,
			ICargoSystem::TOcclusionMap&&,
			std::vector<EntityGraph::SPersistentEntityData>&&) mutable
		{
			SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
			SWarehousePlayerPackingStatus* pStatus = GetPlayerPackingStatus(playerId, playerStatuses);
			if (pStatus == nullptr)
			{
				return;
			}

			if (queryCargoResult != EInventoryContainerRequestResult::Success)
			{
				pStatus->orderStatus.CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(queryCargoResult),
					SSerializedMetaData<EInventoryContainerRequestResult>::nameMap,
					2u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] AsyncGetCargo query Failed for parent entity id [$$] with the error [$$]",
					"queryCargoResult != EInventoryContainerRequestResult::Success",
					pStatus->orderStatus.GetVehicleId(),
					szResult);
				StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
				return;
			}

			ContainerPacking::SUnpackingPlan& rUnpackingPlan = pStatus->unpackingPlan.currentUnpackingPlan;
			if (rUnpackingPlan.repackingPlan.initState != ContainerPacking::SPackingPlan::EInitializationState::Uninitialized)
			{
				pStatus->unpackingPlan = SWarehouseUnpackingPlan();
			}

			const IEntityPtr pParent = gEnv->pEntitySystem->GetEntityPtr(pStatus->orderStatus.GetVehicleId());
			if (!pParent)
			{
				pStatus->orderStatus.CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(EInventoryContainerRequestResult::Success),
					SSerializedMetaData<EInventoryContainerRequestResult>::nameMap,
					2u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] AsyncGetCargo query Failed for parent entity id [$$] vehicle not spawned for non-auto order",
					"queryCargoResult != EInventoryContainerRequestResult::Success",
					pStatus->orderStatus.GetVehicleId(),
					szResult);
				StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
				return;
			}

			const IEntityClass* pParentClass = pParent ? pParent->GetClass() : nullptr;
			const EntityId parentVehicleId = pStatus->orderStatus.GetVehicleId();
			const ECargoPackingResult initResult = CargoPacking::InitializePackingPlanFromGridAndOccupancyVec(
				parentVehicleId,
				pParentClass,
				CargoPacking::ePIF_None,
				gridCapacitiesAndOccupancies,
				rUnpackingPlan.repackingPlan);
			if (initResult != ECargoPackingResult::Success)
			{
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(initResult),
					SSerializedMetaData<ECargoPackingResult>::nameMap,
					17u);
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Cargo packing failed. [$$]", szResult);
				const SWarehouseStatusQuery errQuery(pStatus->orderStatus);
				LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
				StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
				return;
			}

			CargoPacking::SortUnpackingPlanContainersItems(rUnpackingPlan);
			CRY_ASSERT(rUnpackingPlan.repackingPlan.initState == ContainerPacking::SPackingPlan::EInitializationState::Initialized);

			std::vector<ContainerPacking::SContainer*, TempAllocator<ContainerPacking::SContainer*>> sortedCargoGrids;
			sortedCargoGrids.reserve(rUnpackingPlan.repackingPlan.containers.size());
			for (ContainerPacking::SContainer& container : rUnpackingPlan.repackingPlan.containers)
			{
				sortedCargoGrids.push_back(&container);
			}

			std::sort(
				sortedCargoGrids.begin(),
				sortedCargoGrids.end(),
				[](const ContainerPacking::SContainer* pA, const ContainerPacking::SContainer* pB)
				{
					return pA->priority < pB->priority;
				});

			int32 remainingCount = pStatus->orderStatus.CurrentOrder().entityCount;
			for (size_t gridIdx = 0; gridIdx < sortedCargoGrids.size() && remainingCount > 0; ++gridIdx)
			{
				ContainerPacking::SContainer* pGrid = sortedCargoGrids[gridIdx];
				const SInventoryContainerManagerData* pGridData = nullptr;
				for (const SInventoryContainerManagerData& data : rrCargo)
				{
					if (data.containerId == pGrid->containerId)
					{
						pGridData = &data;
						break;
					}
				}

				if (pGridData == nullptr)
				{
					continue;
				}

				for (std::vector<ContainerPacking::SItem>::reverse_iterator itemIt = pGrid->items.rbegin();
					itemIt != pGrid->items.rend() && remainingCount > 0;
					++itemIt)
				{
					const SInventoryContainerManagerEntry* pEntryData = nullptr;
					for (const SInventoryContainerManagerEntry& entry : pGridData->entries)
					{
						if (entry.itemGEID == itemIt->entityId)
						{
							pEntryData = &entry;
							break;
						}
					}

					if (pEntryData == nullptr)
					{
						continue;
					}

					const CryGUID itemMissionId = CargoSystemUtilities::GetMissionIdFromCargoItem(*itemIt, *pEntryData);
					const SWarehouseOrder& currentOrder = pStatus->orderStatus.CurrentOrder();
					if (itemMissionId == currentOrder.missionGUID && itemIt->pEntityClass->GetClassGUID() == currentOrder.entityGuid)
					{
						itemIt->creationRequest.quantity = -1;
						--remainingCount;
						itemIt->sourceContainerId = pGrid->containerId;
					}
				}
			}

			const ECargoPackingResult unpackResult = CargoPacking::GenerateCargoUnpackingPlan(rUnpackingPlan);
			if (unpackResult != ECargoPackingResult::Success)
			{
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(unpackResult),
					SSerializedMetaData<ECargoPackingResult>::nameMap,
					17u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] GenerateCargoUnpackingPlan failed with the result [$$]",
					"GenerateCargoUnpackingPlan Failed",
					szResult);
				const SWarehouseStatusQuery errQuery(pStatus->orderStatus);
				LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
				StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
			}

			IEntity* pPlayerEntity = gEnv->pEntitySystem->GetEntity(playerId);
			TComponentPtr<ISCPlayerPUSpawningComponent> pPlayerSpawning = pPlayerEntity
				? pPlayerEntity->QueryComponent<ISCPlayerPUSpawningComponent>()
				: TComponentPtr<ISCPlayerPUSpawningComponent>();
			const uint32 homeLocationId = pPlayerSpawning ? pPlayerSpawning->GetHomeLocation() : 0;
			if (homeLocationId != 0)
			{
				IPlayerInventoryManager* pPlayerInventoryManager = gEnv->pGame->GetIPlayerInventoryManager();
				pPlayerInventoryManager->AsyncGetPersonalLocationInventoryId(
					playerId,
					homeLocationId,
					[this, playerId](bool success, SInventoryId locationInventoryId)
					{
						SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
						SWarehousePlayerPackingStatus* pStatus = GetPlayerPackingStatus(playerId, playerStatuses);
						if (pStatus == nullptr)
						{
							return;
						}

						if (success && locationInventoryId.IsValid())
						{
							pStatus->orderStatus.CurrentOrder().removalPersonalInventoryId = locationInventoryId.m_holderId;
							pStatus->orderStatus.CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
							UpdateTotalStatusTime(*pStatus);
						}
						else
						{
							pStatus->orderStatus.CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
							CIG_TRACE_ERROR(
								PROFILE_GAME_CARGO,
								"[$$] failed. [$$]",
								"CWarehouseManager::InitializeSellOrder::AsyncGetPersonalLocationInventoryId",
								"fail");
							const SWarehouseStatusQuery errQuery(pStatus->orderStatus);
							LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
							StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
						}
					},
					PROFILE_GAME_CARGO);
			}
			else
			{
				pStatus->orderStatus.CurrentOrder().orderProgress = EWarehouseOrderProgress::kNone;
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Invalid player home location id. [$$]", "fail");
				const SWarehouseStatusQuery errQuery(pStatus->orderStatus);
				LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
				StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
			}
		});
}

void CWarehouseManager::InitializeRepackOrder(
	SWarehousePlayerPackingStatus& packingStatus,
	std::vector<SGridCapacityAndOccupancy>&& gridCapacitiesAndOccupancies)
{
	serviceprotocol::pagination::SPaginationArguments pageRequest;
	SWarehouseOrder& currentOrder = packingStatus.orderStatus.CurrentOrder();
	CRY_ASSERT(currentOrder.type == EWarehouseOrderType::Repack);

	const SInventoryId inventoryId = SInventoryId::Location(
		currentOrder.removalPersonalInventoryId,
		packingStatus.orderStatus.GetLocationId());

	SInventoryEntityQuery query;
	query.m_page = pageRequest;
	query.m_orderBy = 0;
	query.m_inventoryId = inventoryId;
	query.m_queryType = EInventoryQueryType::QUERY_INVENTORY;

	IInventoryContainerManager* pInventoryContainerManager = gEnv->pGame->GetIInventoryContainerManager();
	SWarehousePlayerPackingStatus statusCopy = packingStatus;
	pInventoryContainerManager->AsyncQueryInventory(
		inventoryId,
		query,
		[this, statusCopy, gridCapacitiesAndOccupancies = std::move(gridCapacitiesAndOccupancies)](
			uint64,
			EInventoryContainerRequestResult result,
			serviceprotocol::pagination::SPaginationInfo&&,
			SInventoryQueryResult&& response) mutable
		{
			SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
			SWarehousePlayerPackingStatus* pStatus = GetPlayerPackingStatus(statusCopy.orderStatus.GetPlayerId(), playerStatuses);
			if (pStatus == nullptr)
			{
				return;
			}

			if (result != EInventoryContainerRequestResult::Success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] Call failed result[$$]",
					"CWarehouseManager::InitializeRepackOrder",
					"fail");
				const SWarehouseStatusQuery errQuery(pStatus->orderStatus);
				LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
				StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
				return;
			}

			std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> pendingEntries;
			SWarehouseOrder& currentOrder = pStatus->orderStatus.CurrentOrder();
			for (const EntityId repackGeid : currentOrder.repackEntityIds)
			{
				CRY_ASSERT(repackGeid != INVALID_ENTITYID);
				for (EntityGraph::SEntityNode* pNode : response.inventory.inventoryStowedAggregateRoots)
				{
					if (pNode->entityData.m_entityGEID == repackGeid)
					{
						ContainerPacking::SItem packingItem;
						const IEntityClass* pClass = pNode->entityData.GetClass();
						ContainerPacking::CreatePackingItem(
							currentOrder.playerId,
							pClass->GetClassGUID(),
							1,
							packingItem);
						packingItem.entityId = repackGeid;
						pendingEntries.push_back(packingItem);
						break;
					}
				}
			}

			pStatus->packingPlan = SWarehousePackingPlan();
			const IEntityPtr pParent = gEnv->pEntitySystem->GetEntityPtr(pStatus->orderStatus.GetVehicleId());
			const IEntityClass* pParentClass = pParent ? pParent->GetClass() : nullptr;
			const ECargoPackingResult initResult = gEnv->pCargoSystem->InitializeCargoPackingPlan(
				pStatus->orderStatus.GetVehicleId(),
				pParentClass,
				gridCapacitiesAndOccupancies,
				pStatus->packingPlan.currentPackingPlan);
			if (initResult != ECargoPackingResult::Success)
			{
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(initResult),
					SSerializedMetaData<ECargoPackingResult>::nameMap,
					17u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"CWarehouseManager::InitializeRepackOrder init pack failed for parent entity id [$$] with the packing error [$$]",
					pStatus->orderStatus.GetVehicleId(),
					szResult);
				const SWarehouseStatusQuery errQuery(pStatus->orderStatus);
				LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
				StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
				return;
			}

			const ECargoPackingResult packResult = CargoPacking::GenerateCargoPackingPlan(
				pendingEntries,
				pStatus->packingPlan.currentPackingPlan);
			if (packResult != ECargoPackingResult::Success)
			{
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(packResult),
					SSerializedMetaData<ECargoPackingResult>::nameMap,
					17u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"CWarehouseManager::InitializeRepackOrder GenerateCargoPackingPlan failed for parent entity id [$$] with the packing error [$$]",
					pStatus->orderStatus.GetVehicleId(),
					szResult);
				const SWarehouseStatusQuery errQuery(pStatus->orderStatus);
				LogLocationError(errQuery.playerId, errQuery.locationId, errQuery.vehicleId);
				StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
				return;
			}

			UpdateTotalStatusTime(*pStatus);
			currentOrder.orderProgress = EWarehouseOrderProgress::kNone;
		},
		PROFILE_GAME_CARGO);
}

void CWarehouseManager::FinishProcessingStatus(SWarehousePlayerPackingStatus& playerStatus)
{
	const int32 totalCount = TotalStatusEntityCount(playerStatus);
	int32 packedCount = 0;
	for (const SWarehouseOrder& order : playerStatus.orderStatus.orders)
	{
		packedCount += order.packingNumEntitiesProcessed;
	}
	CRY_ASSERT(totalCount == packedCount);

	const EWarehouseOrderType currentType = playerStatus.orderStatus.CurrentOrder().type;
	const double totalPrice = playerStatus.orderStatus.GetPriceByOrderType(currentType);

	if (IsRemoveOrderType(currentType))
	{
		TComponentPtr<IWallet> pWallet = IComponent::QueryComponent<IWallet>(playerStatus.orderStatus.GetPlayerId());
		if (pWallet)
		{
			SWarehouseOrderStatus statusCopy = playerStatus.orderStatus;
			pWallet->AsyncUpdateCurrencyBalance(
				ECurrencyType::UEC,
				static_cast<int64>(totalPrice),
				CryStringT<char>("CWarehouseManager::UpdateOrderStatuses"),
				SAnalyticsMetaData())
				.OnResolved(
					[this, statusCopy = std::move(statusCopy)](CigError&& error) mutable
					{
						if (error.GetCode() != ECigErrorCode::OK)
						{
							CIG_TRACE_ERROR(
								PROFILE_GAME_CARGO,
								"[$$] Call failed",
								"ProcessSellBatch::AsyncUpdateCurrencyBalance");
							LogLocationError(
								statusCopy.GetPlayerId(),
								statusCopy.GetLocationId(),
								statusCopy.GetVehicleId());
						}
						else if (statusCopy.IsAutoOrderStatus())
						{
							const int64 currentTime = gEnv->pTimer->GetFrameStartTime().GetValue();
							for (SWarehouseOrder& order : statusCopy.orders)
							{
								if (order.IsAutoOrder() && order.beginTimeValue < currentTime)
								{
									order.beginTimeValue = currentTime;
								}
							}

							const EntityId playerId = statusCopy.GetPlayerId();
							UpdatePersistentProgress(
								statusCopy,
								[this, playerId](bool success)
								{
									SCEvt_Warehouse_Auto_Order_Began evt;
									evt.playerId = playerId;
									evt.success = success;
									DispatchEvent(playerId, evt);
								});
						}
						else
						{
							SCEvt_Warehouse_Order_Finished evtFinished;
							evtFinished.status = statusCopy;
							DispatchEvent(statusCopy.GetPlayerId(), evtFinished);
						}
					})
				.Detach();
		}
		else
		{
			CIG_TRACE_ERROR(
				PROFILE_GAME_CARGO,
				"[$$] No wallet for player id[$$]",
				"ProcessSellBatch::AsyncRemoveResourcesFromCargoGrids_DGS",
				playerStatus.orderStatus.GetPlayerId());
			return;
		}
	}
	else if (playerStatus.orderStatus.IsAutoOrderStatus())
	{
		const int64 currentTime = gEnv->pTimer->GetFrameStartTime().GetValue();
		int64 cumulativeDuration = 0;
		for (SWarehouseOrder& order : playerStatus.orderStatus.orders)
		{
			if (order.IsAutoOrder())
			{
				if (order.beginTimeValue < currentTime + cumulativeDuration)
				{
					order.beginTimeValue = currentTime;
				}
				cumulativeDuration += order.durationTimeValue;
			}
		}

		const EntityId playerId = playerStatus.orderStatus.GetPlayerId();
		UpdatePersistentProgress(
			playerStatus.orderStatus,
			[this, playerId](bool success)
			{
				SCEvt_Warehouse_Auto_Order_Began evt;
				evt.playerId = playerId;
				evt.success = success;
				DispatchEvent(playerId, evt);
			});
	}
	else
	{
		SCEvt_Warehouse_Order_Finished evtFinished;
		evtFinished.status = playerStatus.orderStatus;
		DispatchEvent(playerStatus.orderStatus.GetPlayerId(), evtFinished);
	}

	if (!playerStatus.orderStatus.IsAutoOrderStatus())
	{
		RemoveAllOrdersForStatus(SWarehouseStatusQuery(playerStatus.orderStatus));
	}
}

EWarehouseStatusProgress CWarehouseManager::GetPackingStatusProgress(SWarehousePlayerPackingStatus& packingStatus) const
{
	CRY_ASSERT(!packingStatus.orderStatus.orders.empty());

	for (size_t i = 0; i < packingStatus.orderStatus.orders.size(); ++i)
	{
		const SWarehouseOrder& order = packingStatus.orderStatus.orders[i];
		const EWarehouseOrderProgress progress = order.orderProgress;
		if (progress == EWarehouseOrderProgress::kFinished)
		{
			continue;
		}

		if (progress == EWarehouseOrderProgress::kNone)
		{
			return EWarehouseStatusProgress::kInitializing;
		}

		if (i == packingStatus.orderStatus.orders.size() - 1
			&& order.IsSameOrder(packingStatus.orderStatus.CurrentOrder()))
		{
			int32 nextGrid = 0;
			int32 nextEntry = 0;
			FindNextValidPackingIndex(packingStatus.packingPlan, nextGrid, nextEntry);
			if (nextGrid == -1)
			{
				int32 nextUnpackGrid = 0;
				int32 nextUnpackEntry = 0;
				FindNextValidUnpackingIndex(packingStatus.unpackingPlan, nextUnpackGrid, nextUnpackEntry);
				if (nextUnpackGrid == -1)
				{
					return EWarehouseStatusProgress::kFinalizing;
				}
			}
		}

		return EWarehouseStatusProgress::kProcessing;
	}

	return EWarehouseStatusProgress::kFinished;
}

bool CWarehouseManager::GetValueMapForCargoEntryFromDefaultComposition(
	const ContainerPacking::SItem& entry,
	TResourceValueMap& valueMap,
	bool bOnlyImmutable) const
{
	if (entry.pEntityClass == nullptr)
	{
		return false;
	}

	const SResourceContainerParams* pContainerParams = entry.pEntityClass->FindClassComponentParams<IEntityComponentResourceContainer, SResourceContainerParams>();
	if (pContainerParams == nullptr)
	{
		return false;
	}

	if (bOnlyImmutable && !pContainerParams->legacyImmutable && pContainerParams->mutabilityLevel != EResourceContainerMutability::Immutable)
	{
		return false;
	}

	SResourceContainerInitArgs initArgs;
	initArgs.pResourceContainerParams = pContainerParams;
	initArgs.entityId = INVALID_ENTITYID;
	initArgs.generateRandomQuality = false;
	ResourceContainerUtilities::GenerateValueMapFromDefaultComposition(initArgs, valueMap);
	return true;
}

int64 CWarehouseManager::TotalResourcesForPackingPlan(const ContainerPacking::SPackingPlan& packingPlan) const
{
	int64 totalResources = 0;
	for (const ContainerPacking::SContainer& container : packingPlan.containers)
	{
		for (size_t i = static_cast<size_t>(container.numEntriesBeforePacking); i < container.items.size(); ++i)
		{
			TResourceValueMap entryValueMap;
			const ContainerPacking::SItem& item = container.items[i];
			if (!GetValueMapForCargoEntryFromDefaultComposition(item, entryValueMap, true))
			{
				entryValueMap = item.resourceValueMap;
			}

			int64 entryTotal = 0;
			for (const std::pair<SResourceWithQuality<CryGUID>, int64>& resourcePair : entryValueMap.c.m_entries)
			{
				entryTotal += resourcePair.second;
			}
			totalResources += entryTotal;
		}
	}
	return totalResources;
}

int64 CWarehouseManager::TotalResourcesForUnpackingPlan(const SWarehouseUnpackingPlan& unpackingPlan) const
{
	int64 totalResources = 0;
	for (const ContainerPacking::SUnpackingPlan::SUnpackedContainer& container : unpackingPlan.currentUnpackingPlan.unpackedEntriesByContainer)
	{
		for (size_t i = 0; i < container.unpackedEntries.size(); ++i)
		{
			TResourceValueMap entryValueMap;
			const ContainerPacking::SItem& item = container.unpackedEntries[i];
			if (!GetValueMapForCargoEntryFromDefaultComposition(item, entryValueMap, true))
			{
				entryValueMap = item.resourceValueMap;
			}

			int64 entryTotal = 0;
			for (const std::pair<SResourceWithQuality<CryGUID>, int64>& resourcePair : entryValueMap.c.m_entries)
			{
				entryTotal += resourcePair.second;
			}
			totalResources += entryTotal;
		}
	}
	return totalResources;
}

int32 CWarehouseManager::TotalStatusEntityCount(SWarehousePlayerPackingStatus& packingStatus)
{
	int32 totalCount = 0;
	const SWarehouseOrder& currentOrder = packingStatus.orderStatus.CurrentOrder();
	for (const SWarehouseOrder& order : packingStatus.orderStatus.orders)
	{
		if (order.IsSameOrder(currentOrder))
		{
			totalCount += packingStatus.orderStatus.initialCurrentPackingCount;
			int32 planCount = 0;
			if (IsAddOrderType(currentOrder.type))
			{
				for (const ContainerPacking::SContainer& container : packingStatus.packingPlan.currentPackingPlan.containers)
				{
					planCount += static_cast<int32>(container.items.size()) - static_cast<int32>(container.numEntriesBeforePacking);
				}
			}
			else
			{
				for (const ContainerPacking::SUnpackingPlan::SUnpackedContainer& container : packingStatus.unpackingPlan.currentUnpackingPlan.unpackedEntriesByContainer)
				{
					planCount += static_cast<int32>(container.unpackedEntries.size());
				}
			}
			totalCount += planCount;
		}
		else if (order.orderProgress == EWarehouseOrderProgress::kFinished)
		{
			totalCount += order.numEntitiesProcessed;
		}
		else
		{
			totalCount += order.entityCount;
		}
	}
	return totalCount;
}

void CWarehouseManager::UpdateTotalStatusTime(SWarehousePlayerPackingStatus& packingStatus)
{
	SCargoAmount totalPackingAmount;
	const SWarehouseOrder& currentOrder = packingStatus.orderStatus.CurrentOrder();
	for (const SWarehouseOrder& order : packingStatus.orderStatus.orders)
	{
		if (order.IsSameOrder(currentOrder))
		{
			totalPackingAmount.m_microCargoUnits += packingStatus.orderStatus.initialCurrentPackingAmount.m_microCargoUnits;
			if (IsAddOrderType(currentOrder.type))
			{
				const int64 totalMicro = TotalResourcesForPackingPlan(packingStatus.packingPlan.currentPackingPlan);
				totalPackingAmount.m_microCargoUnits += SMicroCargoUnit(totalMicro).microCargoUnits;
			}
			else
			{
				const int64 totalMicro = TotalResourcesForUnpackingPlan(packingStatus.unpackingPlan);
				totalPackingAmount.m_microCargoUnits += SMicroCargoUnit(totalMicro).microCargoUnits;
			}
		}
		else if (order.orderProgress == EWarehouseOrderProgress::kFinished)
		{
			totalPackingAmount.m_microCargoUnits += order.GetTotalProcessedCargoAmount().m_microCargoUnits;
		}
		else
		{
			totalPackingAmount.m_microCargoUnits += order.GetTotalCargoAmount().m_microCargoUnits;
		}
	}

	packingStatus.orderStatus.currentTotalPackingAmount = totalPackingAmount;
	packingStatus.orderStatus.currentTotalPackingCount = TotalStatusEntityCount(packingStatus);

	int32 processedCount = 0;
	for (const SWarehouseOrder& order : packingStatus.orderStatus.orders)
	{
		processedCount += order.packingNumEntitiesProcessed;
	}
	packingStatus.orderStatus.currentPackingProcessedCount = processedCount;

	SCargoAmount processedAmount;
	for (const SWarehouseOrder& order : packingStatus.orderStatus.orders)
	{
		processedAmount.m_microCargoUnits += order.GetPackingProcessedAmount().m_microCargoUnits;
	}
	packingStatus.orderStatus.currentPackingProcessedAmount = processedAmount;

	SCEvt_Warehouse_Order_Time_Update evt;
	evt.status = packingStatus.orderStatus;
	DispatchEvent(packingStatus.orderStatus.GetPlayerId(), evt);
}

bool CWarehouseManager::HasCargoDeckOrders(TVehicleOrdersMap& vehicleMapOrders)
{
	for (const std::pair<EntityId, std::vector<SWarehouseOrder>>& vehPair : vehicleMapOrders)
	{
		for (const SWarehouseOrder& order : vehPair.second)
		{
			if (order.type == EWarehouseOrderType::Buy
				|| order.type == EWarehouseOrderType::Sell
				|| order.type == EWarehouseOrderType::Repack)
			{
				return true;
			}
		}
	}
	return false;
}

void CWarehouseManager::FindNextValidPackingIndex(
	SWarehousePackingPlan& vehiclePackingPlan,
	int32& outGridIdx,
	int32& outEntryIdx) const
{
	outGridIdx = -1;
	outEntryIdx = -1;

	int32 gridIdx = vehiclePackingPlan.currentPackGridIdx;
	int32 entryIdx = vehiclePackingPlan.currentPackEntryIdx;
	CRY_ASSERT(gridIdx >= 0 && entryIdx >= 0);

	while (static_cast<size_t>(gridIdx) < vehiclePackingPlan.currentPackingPlan.containers.size())
	{
		const ContainerPacking::SContainer& container = vehiclePackingPlan.currentPackingPlan.containers[static_cast<size_t>(gridIdx)];
		if (container.items.size() != static_cast<size_t>(container.numEntriesBeforePacking)
			&& static_cast<size_t>(entryIdx) < container.items.size())
		{
			if (entryIdx < static_cast<int32>(container.numEntriesBeforePacking))
			{
				entryIdx = static_cast<int32>(container.numEntriesBeforePacking);
			}
			outGridIdx = gridIdx;
			outEntryIdx = entryIdx;
			return;
		}

		++gridIdx;
		entryIdx = 0;
	}
}

void CWarehouseManager::FindNextValidUnpackingIndex(
	SWarehouseUnpackingPlan& vehicleUnpackingPlan,
	int32& outGridIdx,
	int32& outEntryIdx) const
{
	outGridIdx = -1;
	outEntryIdx = -1;

	int32 gridIdx = vehicleUnpackingPlan.currentPackGridIdx;
	int32 entryIdx = vehicleUnpackingPlan.currentPackEntryIdx;
	CRY_ASSERT(gridIdx >= 0 && entryIdx >= 0);

	while (static_cast<size_t>(gridIdx) < vehicleUnpackingPlan.currentUnpackingPlan.unpackedEntriesByContainer.size())
	{
		const ContainerPacking::SUnpackingPlan::SUnpackedContainer& container = vehicleUnpackingPlan.currentUnpackingPlan.unpackedEntriesByContainer[static_cast<size_t>(gridIdx)];
		if (static_cast<size_t>(entryIdx) < container.unpackedEntries.size())
		{
			outGridIdx = gridIdx;
			outEntryIdx = entryIdx;
			return;
		}

		++gridIdx;
		entryIdx = 0;
	}
}

void CWarehouseManager::InitializeNextPackingBatch(SWarehouseOrderStatus& status)
{
	CRY_ASSERT(IsAddOrderType(status.CurrentOrder().type));

	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	SWarehousePlayerPackingStatus* pPackingStatus = GetPlayerPackingStatus(status.GetPlayerId(), playerStatuses);
	CRY_ASSERT(pPackingStatus);

	SWarehousePackingPlan& vehiclePackingPlan = pPackingStatus->packingPlan;
	vehiclePackingPlan.currentBatchEntries.clear();
	vehiclePackingPlan.batchSize = SCargoAmount(SMicroCargoUnit(0));
	status.currentPackBatchNumEntities = 0;

	SCargoAmount batchUnits;
	if (status.CurrentOrder().IsAutoOrder())
	{
		batchUnits = status.CurrentOrder().GetTotalCargoAmount();
	}
	else
	{
		TComponentPtr<IEntityComponentCargoController> cc = IComponent::QueryComponent<IEntityComponentCargoController>(status.GetVehicleId());
		CRY_ASSERT(cc);
		batchUnits = cc->LoadBatchAmount();
	}

	SWarehouseGridBatchEntries* currentGridEntries = nullptr;
	do
	{
		int32 nextGrid = 0;
		int32 nextEntry = 0;
		FindNextValidPackingIndex(vehiclePackingPlan, nextGrid, nextEntry);
		if (nextGrid == -1)
		{
			break;
		}

		CRY_ASSERT(nextGrid < vehiclePackingPlan.currentPackingPlan.containers.size());
		ContainerPacking::SContainer& currentContainer = vehiclePackingPlan.currentPackingPlan.containers[static_cast<size_t>(nextGrid)];

		if (vehiclePackingPlan.currentBatchEntries.empty() || vehiclePackingPlan.currentPackGridIdx != nextGrid)
		{
			SWarehouseGridBatchEntries newEntries;
			newEntries.gridId = currentContainer.containerId;
			vehiclePackingPlan.currentBatchEntries.push_back(std::move(newEntries));
			currentGridEntries = &vehiclePackingPlan.currentBatchEntries.back();
		}

		CRY_ASSERT(currentGridEntries);
		CRY_ASSERT(nextEntry < currentContainer.items.size());
		ContainerPacking::SItem* pItem = &currentContainer.items[static_cast<size_t>(nextEntry)];
		currentGridEntries->gridEntries.push_back(pItem);

		vehiclePackingPlan.currentPackGridIdx = nextGrid;
		vehiclePackingPlan.currentPackEntryIdx = nextEntry + 1;
		vehiclePackingPlan.currentGridEntityId = currentContainer.containerId;

		TResourceValueMap valueMap;
		if (!GetValueMapForCargoEntryFromDefaultComposition(*pItem, valueMap, true))
		{
			valueMap = pItem->resourceValueMap;
		}

		int64 itemMicro = 0;
		for (const std::pair<SResourceWithQuality<CryGUID>, int64>& resourcePair : valueMap.c.m_entries)
		{
			itemMicro += resourcePair.second;
		}
		vehiclePackingPlan.batchSize.m_microCargoUnits += SMicroCargoUnit(itemMicro).microCargoUnits;
	}
	while (vehiclePackingPlan.batchSize.m_microCargoUnits < batchUnits.m_microCargoUnits);

	status.currentPackBatchAmount = vehiclePackingPlan.batchSize;
	for (const SWarehouseGridBatchEntries& batchEntry : vehiclePackingPlan.currentBatchEntries)
	{
		status.currentPackBatchNumEntities += static_cast<int32>(batchEntry.gridEntries.size());
	}
}

void CWarehouseManager::InitializeNextUnpackingBatch(SWarehouseOrderStatus& status)
{
	CRY_ASSERT(status.CurrentOrder().type == EWarehouseOrderType::Sell || status.CurrentOrder().type == EWarehouseOrderType::Deliver);

	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	SWarehousePlayerPackingStatus* pPackingStatus = GetPlayerPackingStatus(status.GetPlayerId(), playerStatuses);
	CRY_ASSERT(pPackingStatus);

	SWarehouseUnpackingPlan& vehicleUnpackingPlan = pPackingStatus->unpackingPlan;
	vehicleUnpackingPlan.currentBatchEntries.clear();
	vehicleUnpackingPlan.batchSize = SCargoAmount(SMicroCargoUnit(0));
	status.currentPackBatchNumEntities = 0;

	TComponentPtr<IEntityComponentCargoController> cc = IComponent::QueryComponent<IEntityComponentCargoController>(status.GetVehicleId());
	CRY_ASSERT(cc);

	SCargoAmount batchUnits;
	if (status.CurrentOrder().IsAutoOrder())
	{
		batchUnits = status.CurrentOrder().GetTotalCargoAmount();
	}
	else
	{
		batchUnits = cc->UnloadBatchAmount();
	}

	SWarehouseGridBatchEntries* currentGridEntries = nullptr;
	do
	{
		int32 nextGrid = 0;
		int32 nextEntry = 0;
		FindNextValidUnpackingIndex(vehicleUnpackingPlan, nextGrid, nextEntry);
		if (nextGrid == -1)
		{
			break;
		}

		CRY_ASSERT(nextGrid < vehicleUnpackingPlan.currentUnpackingPlan.unpackedEntriesByContainer.size());
		ContainerPacking::SUnpackingPlan::SUnpackedContainer& currentContainer = vehicleUnpackingPlan.currentUnpackingPlan.unpackedEntriesByContainer[static_cast<size_t>(nextGrid)];

		if (vehicleUnpackingPlan.currentBatchEntries.empty() || vehicleUnpackingPlan.currentPackGridIdx != nextGrid)
		{
			SWarehouseGridBatchEntries newEntries;
			newEntries.gridId = currentContainer.rContainer->containerId;
			vehicleUnpackingPlan.currentBatchEntries.push_back(std::move(newEntries));
			currentGridEntries = &vehicleUnpackingPlan.currentBatchEntries.back();
		}

		ContainerPacking::SItem* pItem = &currentContainer.unpackedEntries[static_cast<size_t>(nextEntry)];
		currentGridEntries->gridEntries.push_back(pItem);

		vehicleUnpackingPlan.currentPackGridIdx = nextGrid;
		vehicleUnpackingPlan.currentPackEntryIdx = nextEntry + 1;
		vehicleUnpackingPlan.currentGridEntityId = currentContainer.rContainer->containerId;

		TResourceValueMap valueMap;
		if (!GetValueMapForCargoEntryFromDefaultComposition(*pItem, valueMap, true))
		{
			valueMap = pItem->resourceValueMap;
		}

		int64 itemMicro = 0;
		for (const std::pair<SResourceWithQuality<CryGUID>, int64>& resourcePair : valueMap.c.m_entries)
		{
			itemMicro += resourcePair.second;
		}
		vehicleUnpackingPlan.batchSize.m_microCargoUnits += SMicroCargoUnit(itemMicro).microCargoUnits;
	}
	while (vehicleUnpackingPlan.batchSize.m_microCargoUnits < batchUnits.m_microCargoUnits);

	status.currentPackBatchAmount = vehicleUnpackingPlan.batchSize;
	for (const SWarehouseGridBatchEntries& batchEntry : vehicleUnpackingPlan.currentBatchEntries)
	{
		status.currentPackBatchNumEntities += static_cast<int32>(batchEntry.gridEntries.size());
	}
}

void CWarehouseManager::CancelAllOrdersForPlayer(EntityId playerId)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Server command called on [$$]", "Client");
		return;
	}

	if (playerId == INVALID_ENTITYID)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Parameters [$$]", "Invalid");
		LogLocationError(INVALID_ENTITYID, 0, INVALID_ENTITYID);
		return;
	}

	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
		const char* szName = pPlayer ? pPlayer->GetName() : "UNKNOWN";
		CIG_TRACE_NOTICE(
			PROFILE_GAME_CARGO,
			"[CargoSystem] Canceling all warehouse order for player $$[$$]",
			szName,
			playerId);
	}

	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	if (PlayerHasActiveOrder(playerId))
	{
		RemoveWarehouseStatus(playerId, playerStatuses);
	}

	TTempPlayerOrders newValues;
	newValues.emplace_back(playerId, TLocationOrdersMap());
	SetPersistentValues(
		playerId,
		std::move(newValues),
		[playerId](bool success)
		{
			if (!success)
			{
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$] free form error result[$$]",
					"RemoveAllOrdersForPlayer:SetPersistentValues",
					success);
				LogLocationError(playerId, 0, INVALID_ENTITYID);
				return;
			}

			const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
			if (pPlayer)
			{
				SCEvt_Warehouse_Order_Forfeit evtForfeit;
				evtForfeit.playerId = playerId;
				evtForfeit.locationId = 0;
				evtForfeit.vehicleId = INVALID_ENTITYID;
				evtForfeit.type = EWarehouseForfeitEventType::forfeit;
				gEnv->pEntitySystem->QueueEventToEntity(pPlayer, evtForfeit);
			}
		});
}

void CWarehouseManager::CancelCallback(uint64 requestId)
{
	RemoveRequestId(requestId);
}

void CWarehouseManager::RemoveRequestId(uint64 requestId)
{
	SWriteLockedValue<std::vector<uint64>> validIds(m_validRequestIds);
	std::vector<uint64>::iterator it = std::find(validIds->begin(), validIds->end(), requestId);
	if (it != validIds->end())
	{
		validIds->erase(it);
	}
	else
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Could not find requestId to remove. requestId[$$]", requestId);
	}
}

template <typename TCallback>
void CWarehouseManager::DispatchCallback(uint64 requestId, TCallback&& cb)
{
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_NOTICE(PROFILE_GAME_CARGO, "[CargoSystem] [DispatchCallback] requestId [$$]", requestId);
	}

	SWriteLockedValue<std::vector<uint64>> validIds(m_validRequestIds);
	std::vector<uint64>::iterator it = std::find(validIds->begin(), validIds->end(), requestId);
	if (it != validIds->end())
	{
		validIds->erase(it);
		cb();
	}
}

template <typename TCallback>
void CWarehouseManager::DispatchDeferredCallback(uint64 requestId, TCallback&& cb)
{
	if (g_pCargoSystemCVars->g_cargo.debugLevel >= 2)
	{
		CIG_TRACE_NOTICE(PROFILE_GAME_CARGO, "[CargoSystem] [DispatchDeferredCallback] requestId [$$]", requestId);
	}

	SWriteLockedValue<std::vector<uint64>> validIds(m_validRequestIds);
	std::vector<uint64>::iterator it = std::find(validIds->begin(), validIds->end(), requestId);
	if (it != validIds->end())
	{
		gEnv->pCargoSystem->QueueDeferredCallback(std::move(cb), 1u);
		validIds->erase(it);
	}
}

void CWarehouseManager::RegisterListener(EntityId playerId, TComponentPtr<IComponent> pComponent)
{
	if (!pComponent)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Invalid registered listener for playerId[$$]", playerId);
		return;
	}

	SWriteLockedValue<TRegisteredListeners> listeners(m_registeredListeners);
	std::vector<TComponentPtr<IComponent>>& playerListeners = (*listeners)[playerId];
	if (std::find(playerListeners.begin(), playerListeners.end(), pComponent) == playerListeners.end())
	{
		playerListeners.push_back(pComponent);
	}
}

void CWarehouseManager::UnregisterListener(EntityId playerId, TComponentPtr<IComponent> pComponent)
{
	if (!pComponent)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Invalid unregister listener for playerId[$$]", playerId);
		return;
	}

	SWriteLockedValue<TRegisteredListeners> listeners(m_registeredListeners);
	TRegisteredListeners::iterator it = listeners->find(playerId);
	if (it != listeners->end())
	{
		std::vector<TComponentPtr<IComponent>>& playerListeners = it->second;
		std::vector<TComponentPtr<IComponent>>::iterator compIt = std::find(playerListeners.begin(), playerListeners.end(), pComponent);
		if (compIt != playerListeners.end())
		{
			playerListeners.erase(compIt);
		}
		if (playerListeners.empty())
		{
			listeners->erase(it);
		}
	}
}

bool CWarehouseManager::PlayerHasActiveOrder(EntityId playerId) const
{
	bool bHas = false;
	WithActivePlayerOrderStatus(
		playerId,
		[&playerId, &bHas](const SWarehouseOrderStatus& status)
		{
			if (status.GetPlayerId() == playerId)
			{
				bHas = true;
			}
		});
	return bHas;
}

void CWarehouseManager::WithActivePlayerOrderStatus(
	EntityId playerId,
	CigTemporaryFunction<void(const SWarehouseOrderStatus&)>&& func) const
{
	SReadLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	for (const SWarehousePlayerPackingStatus& status : *playerStatuses)
	{
		if (status.orderStatus.GetPlayerId() == playerId)
		{
			if (func)
			{
				func(status.orderStatus);
			}
			break;
		}
	}
}

SWarehousePlayerPackingStatus* CWarehouseManager::GetPlayerPackingStatus(
	EntityId playerId,
	SWriteLockedValue<TPlayerPackingStatuses>& w)
{
	for (SWarehousePlayerPackingStatus& status : *w)
	{
		if (status.orderStatus.GetPlayerId() == playerId)
		{
			return &status;
		}
	}
	return nullptr;
}

void CWarehouseManager::PlayerExitedLocation(EntityId playerId, uint32 locationId)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Called on [$$]", "non-server");
		return;
	}

	std::vector<EntityId> playerIds;
	playerIds.push_back(playerId);
	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, locationId, playerId](EWarehouseOrderResult result, uint64, TPlayerOrdersMap&& playersOrders)
		{
			if (result != EWarehouseOrderResult::Success)
			{
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(result),
					SSerializedMetaData<EWarehouseOrderResult>::nameMap,
					5u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$], failed result [$$]",
					"CWarehouseManager::PlayerExitedLocation::AsyncQueryPlayerOrders",
					szResult);
				return;
			}

			TPlayerOrdersMap::iterator playerIt = playersOrders.find(playerId);
			if (playerIt == playersOrders.end())
			{
				return;
			}

			TLocationOrdersMap::iterator locIt = playerIt->second.find(locationId);
			if (locIt == playerIt->second.end() || !HasCargoDeckOrders(locIt->second))
			{
				return;
			}

			SCEvt_Warehouse_Order_Forfeit evtForfeit;
			evtForfeit.playerId = playerId;
			evtForfeit.locationId = 0;
			evtForfeit.vehicleId = INVALID_ENTITYID;
			evtForfeit.type = EWarehouseForfeitEventType::WarnExiting;
			const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
			if (pPlayer)
			{
				gEnv->pEntitySystem->QueueEventToEntity(pPlayer, evtForfeit);
			}

			SWriteLockedValue<VectorMap<EntityId, SWarehouseTimerLocation>> playerTimers(m_playerTimers);
			if (playerTimers->find(playerId) == playerTimers->end())
			{
				const SGlobalCargoLoadingParams* pLoadingParams = gEnv->pCargoSystem->GetWarehouseManager()->GetGlobalCargoLoadingParams();
				SWarehouseTimerLocation timerLocation;
				timerLocation.timer.Reset(pLoadingParams->forfeitTimeoutSeconds, 0.0f);
				timerLocation.locationId = locationId;
				playerTimers->insert(std::make_pair(playerId, timerLocation));

				const IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(playerId);
				if (pEntity)
				{
					gEnv->pEntitySystem->AddEntityEventListener(pEntity.GetId(), ENTITY_EVENT_DONE, this);
				}
			}
		});
}

void CWarehouseManager::PlayerEnteredLocation(EntityId playerId, uint32 locationId)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Called on [$$]", "non-server");
		return;
	}

	SWriteLockedValue<VectorMap<EntityId, SWarehouseTimerLocation>> playerTimers(m_playerTimers);
	VectorMap<EntityId, SWarehouseTimerLocation>::iterator it = playerTimers->find(playerId);
	if (it != playerTimers->end() && it->second.locationId == locationId)
	{
		playerTimers->erase(it);

		SCEvt_Warehouse_Order_Forfeit evtForfeit;
		evtForfeit.playerId = playerId;
		evtForfeit.locationId = 0;
		evtForfeit.vehicleId = INVALID_ENTITYID;
		evtForfeit.type = EWarehouseForfeitEventType::WarnEntering;

		const IEntityPtr pPlayer = gEnv->pEntitySystem->GetEntityPtr(playerId);
		if (pPlayer)
		{
			gEnv->pEntitySystem->QueueEventToEntity(pPlayer, evtForfeit);
			gEnv->pEntitySystem->RemoveEntityEventListener(playerId, ENTITY_EVENT_DONE, this);
		}
	}
}

void CWarehouseManager::PlayerSpooledQuantum(EntityId playerId)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Called on [$$]", "non-server");
		return;
	}

	std::vector<EntityId> playerIds;
	playerIds.push_back(playerId);
	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, playerId](EWarehouseOrderResult result, uint64, TPlayerOrdersMap&& playerOrders)
		{
			if (result != EWarehouseOrderResult::Success)
			{
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(result),
					SSerializedMetaData<EWarehouseOrderResult>::nameMap,
					5u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$], failed result [$$]",
					"CWarehouseManager::PlayerExitedLocation::AsyncQueryPlayerOrders",
					szResult);
				return;
			}

			const IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(playerId);
			if (!pEntity || playerOrders.empty())
			{
				return;
			}

			TPlayerOrdersMap::iterator playerIt = playerOrders.find(playerId);
			if (playerIt == playerOrders.end())
			{
				return;
			}

			const uint32 currentLocation = gEnv->pGame->GetIGameFramework()->GetISolarSystem()->GetCurrentLocation(pEntity);
			TLocationOrdersMap::iterator locIt = playerIt->second.find(currentLocation);
			if (locIt != playerIt->second.end() && HasCargoDeckOrders(locIt->second))
			{
				SCEvt_Warehouse_Order_Forfeit evtForfeit;
				evtForfeit.playerId = playerId;
				evtForfeit.locationId = 0;
				evtForfeit.vehicleId = INVALID_ENTITYID;
				evtForfeit.type = EWarehouseForfeitEventType::WarnExiting;
				gEnv->pEntitySystem->QueueEventToEntity(pEntity, evtForfeit);
			}
		});
}

void CWarehouseManager::PlayerDespooledQuantum(EntityId playerId)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Called on [$$]", "non-server");
		return;
	}

	std::vector<EntityId> playerIds;
	playerIds.push_back(playerId);
	AsyncQueryPlayerOrders(
		std::move(playerIds),
		[this, playerId](EWarehouseOrderResult result, uint64, TPlayerOrdersMap&& playerOrders)
		{
			if (result != EWarehouseOrderResult::Success)
			{
				const char* szResult = SerializedMetaDataEnumLookupFromValue(
					static_cast<int64>(result),
					SSerializedMetaData<EWarehouseOrderResult>::nameMap,
					5u);
				CIG_TRACE_ERROR(
					PROFILE_GAME_CARGO,
					"[$$], failed result [$$]",
					"CWarehouseManager::PlayerExitedLocation::AsyncQueryPlayerOrders",
					szResult);
				return;
			}

			const IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(playerId);
			if (!pEntity || playerOrders.empty())
			{
				return;
			}

			TPlayerOrdersMap::iterator playerIt = playerOrders.find(playerId);
			if (playerIt == playerOrders.end())
			{
				return;
			}

			const uint32 currentLocation = gEnv->pGame->GetIGameFramework()->GetISolarSystem()->GetCurrentLocation(pEntity);
			TLocationOrdersMap::iterator locIt = playerIt->second.find(currentLocation);
			if (locIt != playerIt->second.end() && HasCargoDeckOrders(locIt->second))
			{
				SCEvt_Warehouse_Order_Forfeit evtForfeit;
				evtForfeit.playerId = playerId;
				evtForfeit.locationId = 0;
				evtForfeit.vehicleId = INVALID_ENTITYID;
				evtForfeit.type = EWarehouseForfeitEventType::WarnEntering;
				gEnv->pEntitySystem->QueueEventToEntity(pEntity, evtForfeit);
			}
		});
}

void CWarehouseManager::PlayerQuantumTraveled(EntityId playerId, uint32 fromLocationId)
{
	if (!gEnv->bServer)
	{
		CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Called on [$$]", "non-server");
		return;
	}

	CancelCargoDeckOrders(playerId, true, fromLocationId);

	SWriteLockedValue<VectorMap<EntityId, SWarehouseTimerLocation>> playerTimers(m_playerTimers);
	VectorMap<EntityId, SWarehouseTimerLocation>::iterator it = playerTimers->find(playerId);
	if (it != playerTimers->end())
	{
		playerTimers->erase(it);
		gEnv->pEntitySystem->RemoveEntityEventListener(playerId, ENTITY_EVENT_DONE, this);
	}
}

void CWarehouseManager::VehicleDamaged(EntityId playerId, EntityId vehicleId)
{
	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	SWarehousePlayerPackingStatus* pStatus = GetPlayerPackingStatus(playerId, playerStatuses);
	if (pStatus == nullptr)
	{
		return;
	}

	if (pStatus->orderStatus.GetVehicleId() == vehicleId)
	{
		StopOrderStatus(SWarehouseStatusQuery(pStatus->orderStatus));
	}
	else
	{
		CIG_TRACE_ERROR(
			PROFILE_GAME_CARGO,
			"Vehicle not associated with current player warehouse status for vehicle damage event [$$][$$]",
			playerId,
			vehicleId);
	}
}

template <typename TEvent>
void CWarehouseManager::DispatchEvent(EntityId playerId, TEvent& evt)
{
	SWriteLockedValue<TRegisteredListeners> listeners(m_registeredListeners);
	TRegisteredListeners::iterator it = listeners->find(playerId);
	if (it != listeners->end())
	{
		for (TComponentPtr<IComponent>& pComponent : it->second)
		{
			if (pComponent)
			{
				gEnv->pEntitySystem->QueueEventToComponent(pComponent.get(), evt);
			}
		}
	}
}

void CWarehouseManager::TryAddHaulingMissionItemInHaulingOrder(
	const SWarehouseOrder& order,
	const ContainerPacking::SItem& packingItem,
	SCargoHaulingOrder& outHaulingOrder)
{
	SCargoHaulingMissionEntity haulingEntity;
	haulingEntity.entityId = packingItem.entityId;
	haulingEntity.objectiveId = order.missionObjectiveId;
	haulingEntity.isDegraded = false;
	haulingEntity.isDestroyed = false;

	const IEntityPtr pEntity = gEnv->pEntitySystem->GetEntityPtr(packingItem.entityId);
	if (pEntity)
	{
		const TComponentPtr<const IEntityComponentDegradation> pDegradation = pEntity->QueryComponent<const IEntityComponentDegradation>();
		if (pDegradation)
		{
			haulingEntity.isDegraded = pDegradation->HasFullyAccumulated(EAccumulatorType::Wear);
		}

		const TComponentPtr<const IEntityComponentHealth> pHealth = pEntity->QueryComponent<const IEntityComponentHealth>();
		if (pHealth)
		{
			haulingEntity.isDestroyed = pHealth->IsDead();
		}
	}

	CRY_ASSERT(packingItem.creationRequest.quantity > 0 || (packingItem.creationRequest.quantity == ContainerPacking::SUnpackingPlan::kMarkedUnpacked && ContainerPacking::SUnpackingPlan::kMarkedUnpacked == -1));

	const int32 absQuantity = packingItem.creationRequest.quantity > 0 ? packingItem.creationRequest.quantity : -packingItem.creationRequest.quantity;
	const IEntityClass* pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(packingItem.creationRequest.entityClassGUID);
	if (pClass == nullptr)
	{
		CIG_TRACE_WARNING(PROFILE_GAME_CARGO, "Unable to retrieve class for GUID[$$]", packingItem.creationRequest.entityClassGUID);
		SCargoHaulingItem& item = outHaulingOrder.items.emplace_back();
		item.itemType = CryGUID::Null();
		item.cargoType = packingItem.creationRequest.entityClassGUID;
		item.amount = SCargoAmount(SMicroCargoUnit(absQuantity));
		item.cargoEntityIds.push_back(std::move(haulingEntity));
		return;
	}

	const SResourceContainerParams* pContainerParams = pClass->FindClassComponentParams<IEntityComponentResourceContainer, SResourceContainerParams>();
	if (pContainerParams == nullptr)
	{
		SCargoHaulingItem& item = outHaulingOrder.items.emplace_back();
		item.itemType = CryGUID::Null();
		item.cargoType = packingItem.creationRequest.entityClassGUID;
		item.amount = SCargoAmount(SMicroCargoUnit(absQuantity));
		item.cargoEntityIds.push_back(std::move(haulingEntity));
		return;
	}

	TResourceValueMap resourceValues;
	SResourceContainerInitArgs initArgs;
	initArgs.pResourceContainerParams = pContainerParams;
	initArgs.entityId = INVALID_ENTITYID;
	initArgs.generateRandomQuality = false;
	ResourceContainerUtilities::GenerateValueMapFromDefaultComposition(initArgs, resourceValues);

	for (const std::pair<SResourceWithQuality<CryGUID>, int64>& resourcePair : resourceValues.c.m_entries)
	{
		SCargoHaulingItem& item = outHaulingOrder.items.emplace_back();
		item.itemType = packingItem.creationRequest.entityClassGUID;
		item.cargoType = resourcePair.first.resource;
		item.amount = SCargoAmount(SMicroCargoUnit(resourcePair.second * absQuantity));
		item.cargoEntityIds.push_back(haulingEntity);
	}
}

void CWarehouseManager::Debug_CancelSingleOrder(const SWarehouseOrderQuery& query)
{
	SWriteLockedValue<TPlayerPackingStatuses> playerStatuses(m_playerPackingStatusVec);
	SWarehousePlayerPackingStatus* pStatus = GetPlayerPackingStatus(query.playerId, playerStatuses);

	SWarehouseOrder order;
	order.playerId = query.playerId;
	order.locationId = query.locationId;
	order.vehicleId = query.vehicleId;
	order.entityGuid = query.entityGuid;
	order.type = query.type;
	order.orderProgress = EWarehouseOrderProgress::kNone;

	if (pStatus != nullptr && !pStatus->orderStatus.orders.empty())
	{
		pStatus->orderStatus.Debug_RemoveOrder(order);
		if (pStatus->orderStatus.orders.empty())
		{
			RemoveWarehouseStatus(query.playerId, playerStatuses);
		}
	}

	RemoveOrder(query);
}

CWarehouseManager::TLocationOrdersMap& CWarehouseManager::Debug_GetWarehouseInventory()
{
	return ms_debugWarehouseOrderMap;
}

void CWarehouseManager::Debug_ClientRequestWarehouseOrder(SWarehouseOrder&& order, EWarehouseDebugAddMode addMode)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const TComponentPtr<CEntityComponentCargoDebugHelper> pDebugHelper = pClientPlayer->QueryComponent<CEntityComponentCargoDebugHelper>();
		if (pDebugHelper)
		{
			pDebugHelper->RequestWarehouseOrder(std::move(order), addMode);
		}
	}
}

void CWarehouseManager::Debug_ClientRequestRemoveWarehouseOrder(
	uint32 locationId,
	EntityId vehicleId,
	const CryGUID& resourceGuid,
	EWarehouseOrderType type)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const TComponentPtr<CEntityComponentCargoDebugHelper> pDebugHelper = pClientPlayer->QueryComponent<CEntityComponentCargoDebugHelper>();
		if (pDebugHelper)
		{
			pDebugHelper->RequestRemoveWarehouseOrder(locationId, vehicleId, resourceGuid, type);
		}
	}
}

void CWarehouseManager::Debug_ClientRequestRemoveAllWarehouseOrders()
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const TComponentPtr<CEntityComponentCargoDebugHelper> pDebugHelper = pClientPlayer->QueryComponent<CEntityComponentCargoDebugHelper>();
		if (pDebugHelper)
		{
			pDebugHelper->RequestRemoveAllWarehouseOrders();
		}
	}
}

void CWarehouseManager::Debug_ClientRequestBeginWarehouseOrder(
	uint32 locationId,
	EntityId vehicleId,
	const CryGUID& resourceGuid,
	EWarehouseOrderType type)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const TComponentPtr<CEntityComponentCargoDebugHelper> pDebugHelper = pClientPlayer->QueryComponent<CEntityComponentCargoDebugHelper>();
		if (pDebugHelper)
		{
			pDebugHelper->RequestBeginWarehouseOrder(locationId, vehicleId, resourceGuid, type);
		}
	}
}

void CWarehouseManager::Debug_ClientRequestStopWarehouseOrder(
	uint32 locationId,
	EntityId vehicleId,
	const CryGUID& resourceGuid,
	EWarehouseOrderType type)
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const TComponentPtr<CEntityComponentCargoDebugHelper> pDebugHelper = pClientPlayer->QueryComponent<CEntityComponentCargoDebugHelper>();
		if (pDebugHelper)
		{
			pDebugHelper->RequestStopWarehouseOrder(locationId, vehicleId, resourceGuid, type);
		}
	}
}

void CWarehouseManager::Debug_ClientRequestWarehouseInventory()
{
	const IEntityPtr pClientPlayer = gEnv->pGame->GetClientActor();
	if (pClientPlayer)
	{
		const TComponentPtr<CEntityComponentCargoDebugHelper> pDebugHelper = pClientPlayer->QueryComponent<CEntityComponentCargoDebugHelper>();
		if (pDebugHelper)
		{
			pDebugHelper->RequestWarehouseInventory();
		}
	}
}

void CWarehouseManager::Debug_SetWarehouseInventory(TLocationOrdersMap&& orders)
{
	ms_debugWarehouseOrderMap = std::move(orders);
}
