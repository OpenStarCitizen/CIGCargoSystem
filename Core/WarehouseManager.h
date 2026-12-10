#pragma once

#include <ContainerPacking/ContainerPacking.h>
#include <CryCore/Containers/AccumulatingMap.h>
#include <CryCore/Containers/CigFunction.h>
#include <CryCore/Containers/CigTemporaryFunction.h>
#include <CryCore/Containers/VectorMap.h>
#include <CryCore/Multithreading/CigRWLock.h>
#include <CryDataCore/DataCoreRecordRef.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CrySystem/Timer.h>
#include <ICIGCargoSystem/Defs/CargoLoading_def.inl>
#include <ICIGCargoSystem/IWarehouseManager.h>
#include <ICIGCargoSystem/ResourceContainerUtilities.h>
#include <atomic>
#include <deque>
#include <map>
#include <utility>
#include <vector>

struct SCargoHaulingOrder;

class CWarehouseManager : public IWarehouseManager, public IEntityEventListener
{
public:
	struct SWarehouseTransferRequests
	{
		SInventoryId targetInventoryId;
		VectorMap<EntityId, std::vector<SMoveItemRequest>> moveItemRequests;
	};

	struct SWarehouseTimerLocation
	{
		Timer timer;
		uint32 locationId = 0;
	};

	struct SWarehouseAddRequests
	{
		struct SCallbackOrders
		{
			std::vector<SWarehouseOrder> orders;
			TOrderResultCallback callback;
			uint64 requestId = 0;
			EWarehouseOrderResult result = EWarehouseOrderResult::Success;
			int32 currentOrderIdx = 0;
		};

		bool bProcessingAdd = false;
		std::deque<SCallbackOrders> orderQueue;
	};

	using TResourceValueMap = AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, VectorMap<SResourceWithQuality<CryGUID>, int64>>;
	using TDeletionRequests = VectorMap<SInventoryId, std::vector<SDeleteItemRequestParams>>;
	using TPlayerPackingStatuses = std::vector<SWarehousePlayerPackingStatus>;
	using TRegisteredListeners = VectorMap<EntityId, std::vector<TComponentPtr<IComponent>>>;
	using TPlayerOrderEntries = std::vector<std::pair<EntityId, TLocationOrdersMap>, TempAllocator<std::pair<EntityId, TLocationOrdersMap>>>;

	CWarehouseManager() = default;
	virtual ~CWarehouseManager() override = default;

	void DataCore_PostInitialize();
	virtual void OnEntityEvent(IEntityPtr pEntity, SEntityEvent& event) override;
	void Update();

	virtual const SGlobalCargoLoadingParams* GetGlobalCargoLoadingParams() const override;
	virtual CFreeFormVariable<TLocationOrdersMap>& GetOrderFreeFormVariable() override;
	virtual uint64 AsyncQueryVehicleOrders(const SWarehouseVehicleOrderQuery& query, TVehicleOrdersCallback&& callback) override;
	virtual CFuture<CigResult<SWarehouseRequestSuccessData, CigError>> AsyncQueryPlayerOrdersFuture(std::vector<EntityId>&& playerIds, uint64 requestId) override;
	virtual CFuture<CigResult<SWarehouseRequestSuccessData, CigError>> AsyncQueryPlayerDocumentOrdersFuture(std::vector<EntityId>&& playerIds, uint64 requestId) override;
	virtual uint64 AsyncQueryPlayerOrders(std::vector<EntityId>&& playerIds, TPlayerOrdersCallback&& callback) override;
	virtual uint64 AsyncQueryPlayerDocumentOrders(std::vector<EntityId>&& playerIds, TPlayerOrdersCallback&& callback) override;
	virtual uint64 AddOrders(std::vector<SWarehouseOrder>&& orders, TOrderResultCallback&& callback) override;
	virtual uint64 AddOrder(SWarehouseOrder&& order, TOrderResultCallback&& callback) override;
	virtual uint64 BeginOrder(SWarehouseStatusQuery& query, TOrderResultCallback&& callback) override;
	virtual void StopOrderStatus(const SWarehouseStatusQuery& query) override;
	virtual void UpdateVehicleOrderEntityCount(const SWarehouseOrderQuery& query, int32 deltaAmount) override;
	virtual void UpdateMissionOrderEntityCount(const SWarehouseMissionOrderQuery& query, int32 deltaAmount) override;
	virtual void UpdateMissionOrdersEntityCounts(SWarehouseMissionOrderQueryBatch&& queryBatch) override;
	virtual void CancelAllOrdersForStatus(const SWarehouseStatusQuery& query) override;
	virtual void CancelAllOrdersForPlayerLocation(EntityId playerId, uint32 locationId) override;
	virtual void CancelMissionOrder(const SWarehouseMissionOrderQuery& query, TOrderResultCallback&& callback) override;
	virtual void CancelAllMissionOrders(const SWarehouseMultiMissionOrderQuery& query, TOrderResultCallback&& callback) override;
	virtual void CancelAllMissionOrders(const SWarehouseMissionAllOrdersQuery& query, TOrderResultCallback&& callback) override;
	virtual void CancelAllOrdersForPlayer(EntityId playerId) override;
	virtual void CancelCallback(uint64 requestId) override;
	virtual void RegisterListener(EntityId playerId, TComponentPtr<IComponent> pComponent) override;
	virtual void UnregisterListener(EntityId playerId, TComponentPtr<IComponent> pComponent) override;
	virtual bool PlayerHasActiveOrder(EntityId playerId) const override;
	virtual float GetLoadingAreaPerSCULoadRateInSeconds() const override;
	virtual float GetCargoBaseLoadRateInSeconds() const override;
	virtual float GetCargoBaseUnloadRateInSeconds() const override;
	virtual float GetCargoBoxLoadRateInSeconds(uint8 boxSize) const override;
	virtual float GetCargoBoxLoadRateInSeconds(CryGUID entityClassGUID) const override;
	virtual float GetCargoBoxUnloadRateInSeconds(uint8 boxSize) const override;
	virtual float GetCargoBoxUnloadRateInSeconds(CryGUID entityClassGUID) const override;
	virtual uint64 GetTotalCargoBoxLoadRateInSeconds(const std::map<uint8, uint64>& boxCounts) const override;
	virtual uint64 GetTotalCargoBoxUnloadRateInSeconds(const std::map<uint8, uint64>& boxCounts) const override;
	virtual void WithActivePlayerOrderStatus(EntityId playerId, CigTemporaryFunction<void(const SWarehouseOrderStatus&)>&& func) const override;
	virtual void PlayerExitedLocation(EntityId playerId, uint32 locationId) override;
	virtual void PlayerEnteredLocation(EntityId playerId, uint32 locationId) override;
	virtual void PlayerSpooledQuantum(EntityId playerId) override;
	virtual void PlayerDespooledQuantum(EntityId playerId) override;
	virtual void PlayerQuantumTraveled(EntityId playerId, uint32 locationId) override;
	virtual void VehicleDamaged(EntityId vehicleId, EntityId shooterId) override;
	virtual void Debug_ClientRequestWarehouseOrder(SWarehouseOrder&& order, EWarehouseDebugAddMode mode) override;
	virtual void Debug_ClientRequestRemoveWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& entityGuid, EWarehouseOrderType orderType) override;
	virtual void Debug_ClientRequestRemoveAllWarehouseOrders() override;
	virtual void Debug_ClientRequestBeginWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& entityGuid, EWarehouseOrderType orderType) override;
	virtual void Debug_ClientRequestStopWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& entityGuid, EWarehouseOrderType orderType) override;
	virtual void Debug_ClientRequestWarehouseInventory() override;
	virtual void Debug_SetWarehouseInventory(TLocationOrdersMap&& orders) override;
	virtual TLocationOrdersMap& Debug_GetWarehouseInventory() override;
	virtual void Debug_CancelSingleOrder(const SWarehouseOrderQuery& query) override;

private:
	void UpdateOrderStatuses();
	void UpdateTimers();
	void UpdateAddOrders();
	uint64 AddMissionOrder(SWarehouseOrder&& order, TOrderResultCallback&& callback);
	void ClearMissionOrderInventory(SWarehouseOrder& order);
	void RemoveOrder(const SWarehouseOrderQuery& query);
	void RemoveAllOrdersForStatus(const SWarehouseStatusQuery& query);
	void CancelCargoDeckOrders(EntityId playerId, bool bNotifyWarning, uint32 locationId);
	void InitializeNextOrder(SWarehousePlayerPackingStatus& playerStatus);
	void InitializeBuyOrder(SWarehousePlayerPackingStatus& playerStatus, std::vector<SGridCapacityAndOccupancy>&& gridData);
	void InitializeSellOrder(SWarehousePlayerPackingStatus& playerStatus, std::vector<SGridCapacityAndOccupancy>&& gridData);
	void InitializeRepackOrder(SWarehousePlayerPackingStatus& playerStatus, std::vector<SGridCapacityAndOccupancy>&& gridData);
	void InsertRepackOrder(SWarehousePlayerPackingStatus& playerStatus);
	void InitializeNextPackingBatch(SWarehouseOrderStatus& status);
	void InitializeNextUnpackingBatch(SWarehouseOrderStatus& status);
	void FindNextValidPackingIndex(SWarehousePackingPlan& packingPlan, int32& outContainerIdx, int32& outItemIdx) const;
	void FindNextValidUnpackingIndex(SWarehouseUnpackingPlan& unpackingPlan, int32& outContainerIdx, int32& outItemIdx) const;
	void FinishProcessingStatus(SWarehousePlayerPackingStatus& playerStatus);
	EWarehouseStatusProgress GetPackingStatusProgress(SWarehousePlayerPackingStatus& playerStatus) const;
	uint64 AcquireNextRequestId();
	void RemoveRequestId(uint64 requestId);
	void TickCurrentStatus(SWarehousePlayerPackingStatus& playerStatus, const CTimeValue& currentTime);
	void ProcessBuyBatch(SWarehousePlayerPackingStatus& playerStatus);
	void ProcessInventoryLoadBatch(SWarehousePlayerPackingStatus& playerStatus);
	void ProcessSellBatch(SWarehousePlayerPackingStatus& playerStatus);
	void PerformDeletionRequests(SWarehouseOrderStatus& status);
	void UpdateFreeFormProgress(const SWarehouseOrderStatus& status, CigFunction<void(bool)>&& callback);
	void SetFreeFormValues(const EntityId playerId, TPlayerOrderEntries&& orderEntries, CigFunction<void(bool)>&& callback);
	void UpsertDocumentOrderMap(TPlayerOrderEntries&& orderEntries, CigFunction<void(bool)>&& callback);
	void SetPersistentValues(const EntityId playerId, TPlayerOrderEntries&& orderEntries, CigFunction<void(bool)>&& callback);
	void UpdateDocumentProgress(const SWarehouseOrderStatus& status, CigFunction<void(bool)>&& callback);
	void UpdatePersistentProgress(const SWarehouseOrderStatus& status, CigFunction<void(bool)>&& callback);
	void SetNextBatchSCU(SWarehouseOrderStatus& status);
	void GetValueMapForCargoEntry(const ContainerPacking::SItem& item, TResourceValueMap& outValueMap) const;
	bool GetValueMapForCargoEntryFromDefaultComposition(const ContainerPacking::SItem& item, TResourceValueMap& outValueMap, bool bScaleByCapacity) const;
	void AddMapValuesForCargoEntries(const std::vector<ContainerPacking::SItem>& items, TResourceValueMap& outValueMap) const;
	int64 GetTotalValueMapResourceAmount(const TResourceValueMap& valueMap) const;
	int64 GetValueMapDiffAmount(const TResourceValueMap& mapA, const TResourceValueMap& mapB) const;
	bool HasMoreToPack(SWarehousePackingPlan& packingPlan) const;
	bool HasMoreToUnpack(SWarehouseUnpackingPlan& unpackingPlan) const;
	int64 TotalResourcesForPackingPlan(const ContainerPacking::SPackingPlan& packingPlan) const;
	int64 TotalResourcesForUnpackingPlan(const SWarehouseUnpackingPlan& unpackingPlan) const;
	int32 TotalEntitiesForPackingPlan(const ContainerPacking::SPackingPlan& packingPlan) const;
	int32 TotalEntitiesForUnpackingPlan(const SWarehouseUnpackingPlan& unpackingPlan) const;
	int32 TotalStatusEntityCount(SWarehousePlayerPackingStatus& playerStatus);
	SCargoAmount TotalStatusAmount(SWarehousePlayerPackingStatus& playerStatus);
	int32 CurrentStatusEntityCount(SWarehousePlayerPackingStatus& playerStatus);
	SCargoAmount CurrentStatusAmount(SWarehousePlayerPackingStatus& playerStatus);
	void UpdateCurrentStatusProgress(SWarehouseOrderStatus& status);
	void UpdateTotalStatusTime(SWarehousePlayerPackingStatus& playerStatus);
	bool IsAddOrderType(EWarehouseOrderType orderType) const;
	bool IsRemoveOrderType(EWarehouseOrderType orderType) const;
	bool IsCargoDeckOrderType(EWarehouseOrderType orderType) const;
	bool IsMissionOrderForQuery(const SWarehouseOrder& order, const SWarehouseMissionOrderQueryBatchItem& query) const;
	bool IsMissionOrderForQuery(const SWarehouseOrder& order, const SWarehouseMissionOrderQuery& query) const;
	bool HasCargoDeckOrders(VectorMap<EntityId, std::vector<SWarehouseOrder>>& vehicleOrders);
	void TryAddHaulingMissionItemInHaulingOrder(const SWarehouseOrder& order, const ContainerPacking::SItem& item, SCargoHaulingOrder& haulingOrder);
	void CreateGridItems(EntityId playerId, EntityId vehicleId, EntityId containerId, const std::vector<ContainerPacking::SItem*>& items, CigFunction<void(bool)>&& callback);
	int32 CreateCurrentDeletionAndTransferRequests(SWarehouseOrderStatus& status, TDeletionRequests& deletionRequests, SWarehouseTransferRequests& transferRequests, TResourceValueMap& outResourceValues);

	SWarehousePlayerPackingStatus* GetPlayerPackingStatus(EntityId playerId, SWriteLockedValue<TPlayerPackingStatuses>& playerStatuses);
	SWarehouseOrderStatus* CheckCurrentAsyncStatus(SWarehouseOrderStatus& status, SWriteLockedValue<TPlayerPackingStatuses>& playerStatuses);
	SWarehousePlayerPackingStatus* AddWarehouseStatus(std::vector<SWarehouseOrder>& orders, SWriteLockedValue<TPlayerPackingStatuses>& playerStatuses);
	void RemoveWarehouseStatus(EntityId playerId, SWriteLockedValue<TPlayerPackingStatuses>& playerStatuses);

	template<typename TCallback>
	void DispatchCallback(uint64 requestId, TCallback&& cb);

	template<typename TCallback>
	void DispatchDeferredCallback(uint64 requestId, TCallback&& cb);

	template<typename TEvent>
	void DispatchEvent(EntityId playerId, TEvent& evt);

	DataCoreRecordRef<SGlobalCargoLoadingParams> m_globalLoadingParams;
	SReadWriteLockableValue<TPlayerPackingStatuses> m_playerPackingStatusVec;
	SReadWriteLockableValue<TRegisteredListeners> m_registeredListeners;
	SReadWriteLockableValue<std::vector<uint64>> m_validRequestIds;
	SReadWriteLockableValue<VectorMap<EntityId, SWarehouseTimerLocation>> m_playerTimers;
	SReadWriteLockableValue<SWarehouseAddRequests> m_addRequests;
	std::atomic<uint64> m_requestId = 0;

	static TLocationOrdersMap ms_debugWarehouseOrderMap;
};
