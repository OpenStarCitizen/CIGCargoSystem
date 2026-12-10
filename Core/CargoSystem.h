#pragma once

#include "Core/CargoPacking.h"
#include "Core/WarehouseManager.h"
#include <CryCore/Containers/CigFunction.h>
#include <CryCore/Containers/AccumulatingMap.h>
#include <CryCore/Containers/VectorMap.h>
#include <CryCore/DeferredCallbackQueue.h>
#include <CryCore/Multithreading/CigRWLock.h>
#include <CigServices/Future.h>
#include <ContainerPacking/ContainerPacking.h>
#include <EntityGraph/PersistentEntityData.h>
#include <ICIGCargoSystem/CargoUnits.h>
#include <ICIGCargoSystem/ICargoSystem.h>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <IGameDll/IInventoryContainerManager.h>
#include <atomic>
#include <map>
#include <unordered_map>
#include <vector>

class CCargoSystem : public ICargoSystem
{
public:
	using TResourceValueMap = AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, VectorMap<SResourceWithQuality<CryGUID>, int64>>;
	using TEntityResourceMaps = std::map<EntityId, TResourceValueMap>;
	using TOcclusionMap = std::map<EntityId, std::vector<SGridBox>>;
	using TRepackItems = VectorMap<EntityId, std::vector<ContainerPacking::SItem>>;
	using TInventoryContainers = VectorMap<EntityId, const IEntityClass*>;
	using TGetCargoCallback = CigFunction<void(uint64, EInventoryContainerRequestResult, std::vector<EntityId>&&, std::vector<SInventoryContainerManagerData>&&, TOcclusionMap&&, std::vector<EntityGraph::SPersistentEntityData>&&)>;
	using TGetCargoClientCallback = CigFunction<void(uint64, EInventoryContainerRequestResult, std::vector<EntityId>&&, std::vector<SInventoryContainerManagerData>&&, TOcclusionMap&&, std::vector<EntityGraph::SPersistentEntityData>&&, SCargoAmount, SCargoAmount, SCargoAmount)>;
	using TCapacityCallback = CigFunction<void(uint64, ECargoQueryCapacityResult, const SCargoAmount&, const SCargoAmount&, const SCargoAmount&, std::vector<EntityGraph::SPersistentEntityData>&&, std::vector<SGridCapacityAndOccupancy>&&)>;
	using TAddResourcesCallback = CigFunction<void(uint64, ECargoAddResourcesResult)>;
	using TRemoveCallback = CigMoveOnlyFunction<void(uint64, ECargoRemoveResourcesResult)>;
	using TCreateGridItemsCallback = CigFunction<void(uint64, EInventoryContainerRequestResult, std::vector<ICargoSystem::SGridItemCreationParams>&&, std::vector<std::vector<EntityId>>&&)>;
	using TDestroyGridItemsCallback = CigFunction<void(uint64, EInventoryContainerRequestResult)>;
	using TGridItemPredicate = CigFunction<bool(const SInventoryContainerGridItem&)>;
	using TInventoryContainersCallback = CigFunction<void(TInventoryContainers&&)>;
	using TInventoryContainersAndOcclusionCallback = CigFunction<void(TInventoryContainers&&, TOcclusionMap&&)>;

	struct SCreatedItemValueMaps
	{
		uint64 creationIndex = 0;
		CryGUID classGUID;
		TResourceValueMap resourceValueMap;
	};

	struct SCreatedItems
	{
		std::vector<SCreatedItemValueMaps> requestedValueMaps;
		std::vector<EntityId> createdEntityIds;
		EntityId containerId;
		uint64 numCreationRequests = 0;
	};

	struct SRanksByItemRequest
	{
		CryGUID itemGUID;
		std::vector<CryStringT<char>> ranks;
	};

	struct SRequestAddResourcesData
	{
		TAddResourcesCallback callback;
		uint64 capacityAndOccupancyRequest = 0;
		std::vector<uint64> createCargoItemRequests;
		std::vector<SCreatedItems> createdItems;
		uint64 batchInitRequestId = 0;
		EntityId legalOwnerId;
		bool createdAllItems = true;
	};

	struct SRequestCapacityData
	{
	};

	struct SRequestCreateData
	{
		struct SProcessedItems
		{
			uint32 itemsProcessed = 0;
			uint32 currentQuantityProcessed = 0;
		};

		uint32 containerCount = 0;
		std::vector<ICargoSystem::SGridItemCreationParams> items;
		SProcessedItems processedItems;
		TOcclusionMap occlusionMap;
		TCreateGridItemsCallback callback;
		EntityId legalOwnerId;
	};

	struct SRequestDeleteData
	{
		TDestroyGridItemsCallback callback;
	};

	struct SRequestGetData
	{
		uint32 containerCount = 0;
		std::vector<EntityId> containerIds;
		std::vector<SInventoryContainerManagerData> data;
		TOcclusionMap occlusionMap;
		TGetCargoCallback callback;
	};

	struct SRequestGetDataClient
	{
		TGetCargoClientCallback callback;
	};

	struct SRequestRemoveEntityClassData
	{
		struct SDeleteItemRequestAndInventoryId
		{
			SDeleteItemRequestParams deleteItemRequestParams;
			EntityId inventoryId;
		};

		EntityId parentEntityId;
		std::vector<ICargoSystem::SEntityClassQuantityEntry> entityClassQuantities;
		SInventoryId affectedInventoryId;
		std::vector<EntityId> looseEntityIds;
		TRemoveCallback callback;
		uint64 getCargoRequestId = 0;
		std::vector<SGridCapacityAndOccupancy> gridCapacitiesAndOccupancies;
		ContainerPacking::SUnpackingPlan unpackingPlan;
		TRepackItems repackItems;
		std::vector<uint64> transferRequestIds;
		CFutureHandle deleteFutureHandle;

		SRequestRemoveEntityClassData() = default;
		SRequestRemoveEntityClassData(SRequestRemoveEntityClassData&& other) = default;
		~SRequestRemoveEntityClassData() = default;
		SRequestRemoveEntityClassData& operator=(SRequestRemoveEntityClassData&& other) = default;
	};

	struct SRequestRemoveEntityIdData
	{
		struct SDeleteItemRequestAndInventoryId
		{
			SDeleteItemRequestParams deleteItemRequestParams;
			EntityId inventoryId;
		};

		EntityId parentEntityId;
		std::vector<EntityId> entityIdEntries;
		TRemoveCallback callback;
		uint64 getCargoRequestId = 0;
		std::vector<SGridCapacityAndOccupancy> gridCapacitiesAndOccupancies;
		ContainerPacking::SUnpackingPlan unpackingPlan;
		TRepackItems repackItems;
		std::vector<uint64> transferRequestIds;
		CFutureHandle deleteFutureHandle;

		SRequestRemoveEntityIdData() = default;
		SRequestRemoveEntityIdData(SRequestRemoveEntityIdData&& other) = default;
		~SRequestRemoveEntityIdData() = default;
		SRequestRemoveEntityIdData& operator=(SRequestRemoveEntityIdData&& other) = default;
	};

	struct SRequestRemoveResourcesData
	{
		struct SDeleteItemRequestAndInventoryId
		{
			SDeleteItemRequestParams deleteItemRequestParams;
			EntityId inventoryId;
		};

		EntityId parentEntityId;
		std::vector<ICargoSystem::SSellingResourceQuantityEntry> resourceQuantities;
		SInventoryId affectedInventoryId;
		std::vector<EntityId> looseEntityIds;
		TRemoveCallback callback;
		uint64 getCargoRequestId = 0;
		std::vector<SGridCapacityAndOccupancy> gridCapacitiesAndOccupancies;
		std::map<EntityId, SDeleteItemRequestAndInventoryId> deleteItemRequestsByEntity;
		uint64 getResourcesRequestId = 0;
		ContainerPacking::SUnpackingPlan unpackingPlan;
		std::vector<ICargoSystem::SSellingResourceQuantityEntry> splitAndRepackedResources;
		TEntityResourceMaps entityResourceMaps;
		std::vector<uint64> addSplitResourcesRequestIds;
		std::vector<uint64> transferRequestIds;
		CFutureHandle deleteFutureHandle;

		SRequestRemoveResourcesData() = default;
		SRequestRemoveResourcesData(SRequestRemoveResourcesData&& other) = default;
		~SRequestRemoveResourcesData() = default;
		SRequestRemoveResourcesData& operator=(SRequestRemoveResourcesData&& other) = default;
	};

	struct SRequestTotalCapacityAndOccupancyData
	{
		TCapacityCallback callback;
		uint64 getCargoRequest = 0;
	};

	using TGetRequests = VectorMap<uint64, SRequestGetData>;
	using TGetClientRequests = VectorMap<uint64, SRequestGetDataClient>;
	using TCreateRequests = VectorMap<uint64, SRequestCreateData>;
	using TDeleteRequests = VectorMap<uint64, SRequestDeleteData>;
	using TTotalCapacityRequests = VectorMap<uint64, SRequestTotalCapacityAndOccupancyData>;
	using TAddResourcesRequests = VectorMap<uint64, SRequestAddResourcesData>;
	using TRemoveResourcesRequests = VectorMap<uint64, SRequestRemoveResourcesData>;
	using TRemoveEntityClassRequests = VectorMap<uint64, SRequestRemoveEntityClassData>;
	using TRemoveEntityIdRequests = VectorMap<uint64, SRequestRemoveEntityIdData>;

	CCargoSystem() = default;
	virtual ~CCargoSystem() override = default;

	virtual void DataCore_PostInitialize() override;
	virtual void CompleteInit() override;
	virtual void Initialize() override;
	virtual void Update() override;
	virtual void DebugGuiUpdate() override;
	virtual const SCargoDebugCVars& GetCVars() const override;
	virtual CFreeFormVariable<SResourceCrcState>& GetFreeFormValueMap() override;
	virtual IWarehouseManager& GetWarehouseManager() override;
	virtual const IContainerPacking& GetContainerPacking() const override;
	virtual void RegisterResources() override;
	virtual void RegisterVehicleDefaultCargo() override;
	virtual CryGUID FindResource(uint32 resourceCRC) const override;
	virtual SCargoAmount FindShipDefaultCargoCapacity(const IEntityClass* pEntityClass) const override;
	virtual uint64 AsyncGetCargo_DGS(EntityId entityId, TGetCargoCallback&& callback) override;
	virtual uint64 AsyncGetCargo_Client(EntityId entityId, TGetCargoClientCallback&& callback) override;
	virtual uint64 AsyncGetTotalCargoCapacityAndOccupancy(EntityId parentEntityId, TCapacityCallback&& callback) override;
	virtual uint64 AsyncAddResourcesToCargoGrids_DGS(EntityId parentEntityId, EntityId legalOwnerId, std::vector<ICargoSystem::SResourceQuantityEntry>&& addedResources, TAddResourcesCallback&& callback) override;
	virtual uint64 AsyncRemoveResourcesFromCargoGrids_DGS(EntityId parentEntityId, std::vector<ICargoSystem::SSellingResourceQuantityEntry>&& removedResources, const SInventoryId& affectedInventoryId, eastl::vector<EntityId>&& ownerIdAuthorizationList, TRemoveCallback&& callback) override;
	virtual uint64 AsyncRemoveCargo_DGS(EntityId parentEntityId, std::vector<ICargoSystem::SSellingResourceQuantityEntry>&& removedResources, std::vector<EntityId>&& looseCargoEntityIds, const SInventoryId& affectedInventoryId, eastl::vector<EntityId>&& ownerIdAuthorizationList, TRemoveCallback&& callback) override;
	virtual uint64 AsyncRemoveCargo_DGS(EntityId parentEntityId, std::vector<ICargoSystem::SEntityClassQuantityEntry>&& removedEntityClassEntries, std::vector<EntityId>&& looseCargoEntityIds, const SInventoryId& affectedInventoryId, eastl::vector<EntityId>&& ownerIdAuthorizationList, TRemoveCallback&& callback) override;
	virtual uint64 AsyncRemoveCargo_DGS(EntityId parentEntityId, std::vector<EntityId>&& removedEntityIdEntries, TRemoveCallback&& callback) override;
	virtual uint64 AsyncCreateGridItemsToEntity(EntityId entityId, EntityId legalOwnerId, std::vector<ICargoSystem::SGridItemCreationParams>&& items, TCreateGridItemsCallback&& callback) override;
	virtual uint64 AsyncDestroyGridItemsFromEntity(EntityId entityId, TGridItemPredicate&& removalPredicate, TDestroyGridItemsCallback&& callback) override;
	virtual void CancelRequest(uint64 requestId) override;
	virtual void SendCargoHintToPlayer(EntityId playerId, EHintEventType::Enum type) const override;
	virtual ECargoPackingResult InitializeCargoPackingPlan(EntityId parentEntityId, const IEntityClass* pParentClass, const std::vector<SGridCapacityAndOccupancy>& gridData, ContainerPacking::SPackingPlan& packingPlan) const override;
	virtual ECargoPackingResult GenerateCargoPackingPlan(std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>>& pendingEntries, ContainerPacking::SPackingPlan& packingPlan) const override;
	virtual std::vector<SDebugPlayerVehicleInfo>& Debug_GetPlayerVehicleListInfo() const override;
	virtual void Debug_SetPlayerVehicleListInfo(EInventoryContainerRequestResult result, std::vector<SStowContext>&& entityData, std::vector<SDebugVehicleExtraData>&& extraData) override;
	virtual void Debug_ClientRequestAddResources(EntityId vehicleId, uint32 amount, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode, EntityId legalOwnerId) override;
	virtual void Debug_ClientRequestRemoveResources(EntityId vehicleId, uint32 amount, const CryGUID& resourceGuid, ECargoDebugRequestMode removeMode, EntityId legalOwnerId) override;
	virtual void Debug_ClientRequestCreateEntities(EntityId vehicleId, std::vector<std::pair<CryGUID, uint32>>&& items, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode, EntityId legalOwnerId) override;
	virtual void Debug_ClientRequestDestroyEntities(EntityId vehicleId, std::vector<std::pair<CryGUID, uint32>>&& items, ECargoDebugRequestMode removeMode) override;
	virtual void Debug_ClientRequestModifyResourceEntities(EntityId vehicleId, VectorMap<EntityId, std::vector<std::pair<CryGUID, int64>>>&& entityResources) override;
	virtual void Debug_ClientRefreshPlayerVehicleListInfo(bool bForce) override;
	virtual void Debug_ClientRefreshEntityResources(EntityId vehicleId, std::vector<std::pair<CryGUID, EntityId>>&& entities, bool bForce) override;
	virtual TEntityResourceMaps& Debug_GetEntityResources() const override;
	virtual void Debug_SetEntityResources(TEntityResourceMaps&& entityResources) override;
	virtual void Debug_RequestOpenLoadingPlatform(EntityId platform) const override;
	virtual void Debug_RequestCloseLoadingPlatform(EntityId platform) const override;
	virtual void Debug_RequestSpawnShip(EntityId managerId, const char* vehicleSpawnName, EntityId landingArea, EntityId actorEntity) const override;

	void CreatePackingItem(const SInventoryContainerManagerEntry& containerEntry, const Vec3& itemDimensions, ContainerPacking::SItem& outItem);
	void AsyncRetrieveAllInventoryContainersForEntity(EntityId entityId, TInventoryContainersCallback&& callback);
	void AsyncRetrieveAllInventoryContainersAndOcclusionForEntity(EntityId entityId, TInventoryContainersAndOcclusionCallback&& callback);

private:
	virtual void GetCargoResponse_Client(uint64 requestId, EInventoryContainerRequestResult result, std::vector<EntityId>&& containerIds, std::vector<SInventoryContainerManagerData>&& data, TOcclusionMap&& occlusionMap, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerData, SCargoAmount capacity, SCargoAmount occupancyRaw, SCargoAmount occupancyEffective) override;
	virtual IEntityComponentResourceContainer::SGlobalState* GetResourceContainerGlobalState() const override;
	virtual void QueueDeferredCallback(CigMoveOnlyFunction<void(int)>&& deferredCallback, uint32 frameDelay) override;

	bool RegisterResource(CryGUID resourceGUID);
	bool RegisterShipDefaultCargoCapacity(const IEntityClass* pEntityClass);
	bool AsyncProcessLooseItemAndResourceContainerRequest(uint64 requestId, EntityId entityId);
	void DestroyLooseItems(uint64 requestId);
	void DestroyLooseEntities(uint64 requestId);
	void RepackUnstowedVehicle_Resources(uint64 requestId, TRepackItems&& repackItems);
	void RepackStowedVehicle_Resources(uint64 requestId, TRepackItems&& repackItems);
	void RepackUnstowedVehicle_EntityClasses(uint64 requestId, TRepackItems&& repackItems);
	void RepackStowedVehicle_EntityClasses(uint64 requestId, TRepackItems&& repackItems);
	void RepackUnstowedVehicle_EntityIds(uint64 requestId, TRepackItems&& repackItems);
	void RepackStowedVehicle_EntityIds(uint64 requestId, TRepackItems&& repackItems);
	void RepackResources(uint64 requestId, bool bStowed);
	uint64 AsyncCreateGridItemsToEntity_Impl(EntityId entityId, EntityId legalOwnerId, bool bValidateCanFit, std::vector<ICargoSystem::SGridItemCreationParams>&& items, TCreateGridItemsCallback&& callback);
	void CancelTotalCapacityAndOccupancyRequest(uint64 requestId);
	void CancelAddResourcesRequest(uint64 requestId);
	void CancelRemoveResourcesRequest(uint64 requestId);
	void DeleteRequest(uint64 requestId);
	void ValidateDefaultCargoContainers();

	template<typename TRequestMap, typename... TArgs>
	void DispatchAndDeleteRequest(uint64 requestId, SWriteLockedValue<TRequestMap>& requests, TArgs... args);

	CDeferredCallbackQueue<int> m_callbackQueue;
	std::atomic<uint64> m_requestId { 0 };
	SReadWriteLockableValue<TGetRequests> m_getRequests;
	SReadWriteLockableValue<TGetClientRequests> m_getRequestsClient;
	SReadWriteLockableValue<TCreateRequests> m_createRequests;
	SReadWriteLockableValue<TDeleteRequests> m_deleteRequests;
	SReadWriteLockableValue<TCreateRequests> m_capacityRequests;
	SReadWriteLockableValue<TTotalCapacityRequests> m_totalCapacityAndOccupancyRequests;
	SReadWriteLockableValue<TAddResourcesRequests> m_addResourcesRequests;
	SReadWriteLockableValue<TRemoveResourcesRequests> m_removeResourcesRequests;
	SReadWriteLockableValue<TRemoveEntityClassRequests> m_removeEntityClassRequests;
	SReadWriteLockableValue<TRemoveEntityIdRequests> m_removeEntityIdRequests;
	CIGRWLock m_lock;
	std::unordered_map<uint32, CryGUID> m_resourceGUIDCrcMap;
	std::unordered_map<const IEntityClass*, SCargoAmount> m_classPtrCargoAmountMap;
	CWarehouseManager m_warehouseManager;
	CContainerPacking m_containerPacking;
	bool m_hasValidatedDefaultCargoContainers = false;
	CargoPacking::SPackingUnitTestDriver m_packingUnitTestDriver;

	static bool ms_bDebugRefresingList;
	static std::vector<SDebugPlayerVehicleInfo> ms_debugPlayerVehicleListInfo;
	static bool ms_bDebugRefreshingResources;
	static TEntityResourceMaps ms_debugEntityResources;
};

extern CCargoSystem* g_pCargoSystem;
