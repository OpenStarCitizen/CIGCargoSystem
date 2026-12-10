#pragma once

#include <ContainerPacking/ContainerPacking.h>
#include <CryCore/Containers/CigFunction.h>
#include <CryCore/Containers/CigTemporaryFunction.h>
#include <CryCore/Containers/VectorMap.h>
#include <CryCore/CryGUID.h>
#include <CryCore/CryString.h>
#include <CryEntitySystem/EntityId.h>
#include <CryEntitySystem/IComponent.h>
#include <CryEntitySystem/IComponentEvent.h>
#include <CryEntitySystem/IComponentPtr.h>
#include <CrySystem/PauseableTimer.h>
#include <CrySystem/TimeValue.h>
#include <CigServices/CigError.h>
#include <CigServices/CigResult.h>
#include <CigServices/Future.h>
#include <ICIGCargoSystem/CargoUnits.h>
#include <ICIGCargoSystem/Defs/CargoLoading_def.inl>
#include <IGameDll/IInventoryContainerManager.h>
#include <eastl/vector.h>
#include <map>
#include <set>
#include <vector>

template<typename T>
class CFreeFormVariable;
class CWarehouseManager;

enum class EWarehouseOrderResult : int32
{
	Success = 0,
	Fail = 1,
	Fail_InsufficientSpace = 2,
	Fail_InsufficientCargo = 3,
	Fail_InvalidParameters = 4
};

enum class EWarehouseOrderType : int32
{
	Buy = 0,
	Sell = 1,
	Pickup = 2,
	Deliver = 3,
	AutomatedBuy = 4,
	AutomatedSell = 5,
	Repack = 6,
	UNDEFINED = 7
};

enum class EWarehouseOrderProgress : int32
{
	kInitializing = 0,
	kProcessing = 1,
	kBatchProcessing = 2,
	kFinished = 3,
	kNone = 4
};

enum class EWarehouseStatusProgress : int32
{
	kInitializing = 0,
	kProcessing = 1,
	kFinishing = 2,
	kFinished = 3,
	kNone = 4
};

enum class EWarehouseForfeitType : int32
{
	WarnEntering = 0,
	WarnExiting = 1,
	forfeit = 2
};

enum class EWarehouseDebugAddMode : int32
{
	kAmount = 0,
	kPercent = 1,
	kNone = 2
};

struct SWarehouseOrder
{
	SWarehouseOrder() = default;
	SWarehouseOrder(const SWarehouseOrder&) = default;
	SWarehouseOrder(
		EntityId _playerId,
		uint32 _locationId,
		EntityId _vehicleId,
		EWarehouseOrderType _type,
		CryGUID _entityGuid,
		int32 _entityCount,
		double _price)
		: playerId(_playerId)
		, locationId(_locationId)
		, vehicleId(_vehicleId)
		, entityGuid(_entityGuid)
		, entityCount(_entityCount)
		, type(_type)
		, price(_price)
	{
	}
	~SWarehouseOrder() = default;
	SWarehouseOrder& operator=(const SWarehouseOrder&) = default;

	bool IsSameOrder(const SWarehouseOrder& other) const;
	bool IsAutoOrder() const;
	bool IsMissionOrder() const;
	SCargoAmount GetPerEntityCargoAmount() const;
	SCargoAmount GetTotalCargoAmount() const;
	SCargoAmount GetTotalProcessedCargoAmount() const;
	SCargoAmount GetCargoAmountRemaining() const;
	CTimeValue GetAutoOrderFinishTime() const;
	SCargoAmount GetPackingProcessedAmount() const;
	SInventoryId GetInventoryId() const;

	EntityId playerId;
	uint32 locationId = 0;
	EntityId vehicleId;
	CryGUID entityGuid;
	int32 entityCount = 0;
	EWarehouseOrderType type = EWarehouseOrderType::UNDEFINED;
	double price = 0.0;
	int32 numEntitiesProcessed = 0;
	int32 packingNumEntitiesProcessed = 0;
	EWarehouseOrderProgress orderProgress = EWarehouseOrderProgress::kNone;
	EntityId pickupInventoryId;
	EntityId removalPersonalInventoryId;
	int64 beginTimeValue = 0;
	int64 durationTimeValue = 0;
	std::vector<EntityId> repackEntityIds;
	CryGUID missionGiverGUID;
	CryGUID missionGUID;
	CryStringT<char> missionObjectiveId;
	float debugRatePerSCU = 0.0f;
	int64 debugBatchSize = 0;
	eastl::vector<EntityId> ownerIdSellingFrom;
};

struct SWarehouseOrderStatus
{
	friend class CWarehouseManager;

	explicit SWarehouseOrderStatus(std::vector<SWarehouseOrder>& _orders);
	SWarehouseOrderStatus(const SWarehouseOrderStatus&) = default;
	SWarehouseOrderStatus(SWarehouseOrderStatus&&) = default;
	~SWarehouseOrderStatus() = default;
	SWarehouseOrderStatus& operator=(const SWarehouseOrderStatus&) = default;
	SWarehouseOrderStatus& operator=(SWarehouseOrderStatus&&) = default;

	EntityId GetPlayerId() const;
	uint32 GetLocationId() const;
	EntityId GetVehicleId() const;
	CTimeValue GetTimeTotal() const;
	CTimeValue GetTimeElapsed() const;
	SCargoAmount GetTotalCargoAmount() const;
	double GetPriceByOrderType(EWarehouseOrderType type) const;
	float GetLoadRateByOrder(const SWarehouseOrder& order) const;
	bool TryUpdateCurrentOrderIdx();
	EWarehouseStatusProgress GetStatusProgress() const;
	float StatusProgressPercent() const;
	const SWarehouseOrder& CurrentOrder() const;
	SWarehouseOrder& CurrentOrder();
	bool IsAutoOrderStatus() const;
	void Debug_RemoveOrder(const SWarehouseOrder& order);

	float currentProgressPercent = 0.0f;
	SCargoAmount currentPackBatchAmount;
	int32 currentPackBatchNumEntities = 0;
	int32 currentPackingProcessedCount = 0;
	SCargoAmount currentPackingProcessedAmount;
	int32 currentTotalPackingCount = 0;
	SCargoAmount currentTotalPackingAmount;
	int32 initialCurrentPackingCount = 0;
	SCargoAmount initialCurrentPackingAmount;
	int32 asyncProcessCount = 0;
	PauseableTimer currentProcessTimer = PauseableTimer(ETIMER_GAME);
	std::vector<SWarehouseOrder> orders;
	VectorMap<SInventoryId, std::vector<SDeleteItemRequestParams>> deletionRequests;
	EntityId vehicleId;

private:
	void InsertCurrentRepackOrder(SWarehouseOrder&& order);

	uint32 currentOrderIdx = 0;
};

struct SWarehouseOrderQuery
{
	SWarehouseOrderQuery() = default;
	SWarehouseOrderQuery(
		EntityId _playerId,
		uint32 _locationId,
		EntityId _vehicleId,
		EWarehouseOrderType _type,
		CryGUID _entityGuid)
		: playerId(_playerId)
		, locationId(_locationId)
		, vehicleId(_vehicleId)
		, type(_type)
		, entityGuid(_entityGuid)
	{
	}

	SWarehouseOrderQuery& operator=(const SWarehouseOrderQuery&) = default;

	bool operator==(const SWarehouseOrderQuery& rhs) const
	{
		return playerId == rhs.playerId
			&& locationId == rhs.locationId
			&& vehicleId == rhs.vehicleId
			&& type == rhs.type
			&& entityGuid == rhs.entityGuid;
	}

	EntityId playerId;
	uint32 locationId = 0;
	EntityId vehicleId;
	EWarehouseOrderType type = EWarehouseOrderType::UNDEFINED;
	CryGUID entityGuid;
};

struct SWarehouseMissionOrderQuery
{
	SWarehouseMissionOrderQuery(
		EntityId _playerId,
		uint32 _locationId,
		EntityId _inventoryId,
		EWarehouseOrderType _type,
		CryGUID _entityGuid,
		CryGUID _missionGiverGuid,
		CryGUID _missionGuid)
		: playerId(_playerId)
		, locationId(_locationId)
		, inventoryId(_inventoryId)
		, type(_type)
		, entityGuid(_entityGuid)
		, missionGiverGuid(_missionGiverGuid)
		, missionGuid(_missionGuid)
	{
	}

	EntityId playerId;
	uint32 locationId = 0;
	EntityId inventoryId;
	EWarehouseOrderType type = EWarehouseOrderType::UNDEFINED;
	CryGUID entityGuid;
	CryGUID missionGiverGuid;
	CryGUID missionGuid;
};

struct SWarehouseMissionOrderQueryBatchItem
{
	SWarehouseMissionOrderQueryBatchItem(
		EntityId _playerId,
		EWarehouseOrderType _type,
		CryGUID _entityGuid,
		CryGUID _missionGuid,
		int32 _entityAmount)
		: playerId(_playerId)
		, type(_type)
		, entityGuid(_entityGuid)
		, missionGuid(_missionGuid)
		, entityAmount(_entityAmount)
	{
	}

	EntityId playerId;
	EWarehouseOrderType type = EWarehouseOrderType::UNDEFINED;
	CryGUID entityGuid;
	CryGUID missionGuid;
	int32 entityAmount = 0;
};

struct SWarehouseMissionOrderQueryBatch
{
	SWarehouseMissionOrderQueryBatch(uint32 _locationId, EntityId _inventoryId, CryGUID _missionGiverGuid)
		: locationId(_locationId)
		, inventoryId(_inventoryId)
		, missionGiverGuid(_missionGiverGuid)
	{
	}
	SWarehouseMissionOrderQueryBatch(const SWarehouseMissionOrderQueryBatch&) = default;
	SWarehouseMissionOrderQueryBatch(SWarehouseMissionOrderQueryBatch&&) = default;
	~SWarehouseMissionOrderQueryBatch() = default;
	SWarehouseMissionOrderQueryBatch& operator=(const SWarehouseMissionOrderQueryBatch&) = default;
	SWarehouseMissionOrderQueryBatch& operator=(SWarehouseMissionOrderQueryBatch&&) = default;

	uint32 locationId = 0;
	EntityId inventoryId;
	CryGUID missionGiverGuid;
	std::vector<SWarehouseMissionOrderQueryBatchItem> queries;
};

struct SWarehouseMissionAllOrdersQuery
{
	explicit SWarehouseMissionAllOrdersQuery(EntityId _playerId)
		: playerId(_playerId)
	{
	}
	SWarehouseMissionAllOrdersQuery(const SWarehouseMissionAllOrdersQuery&) = default;
	SWarehouseMissionAllOrdersQuery(SWarehouseMissionAllOrdersQuery&&) = default;
	~SWarehouseMissionAllOrdersQuery() = default;
	SWarehouseMissionAllOrdersQuery& operator=(const SWarehouseMissionAllOrdersQuery&) = default;
	SWarehouseMissionAllOrdersQuery& operator=(SWarehouseMissionAllOrdersQuery&&) = default;

	EntityId playerId;
	std::vector<CryGUID> missionGUIDs;
};

struct SWarehouseMultiMissionOrderQuery
{
	SWarehouseMultiMissionOrderQuery(
		EntityId _playerId,
		EntityId _inventoryId,
		EWarehouseOrderType _type,
		CryGUID _entityGuid,
		CryGUID _missionGiverGuid,
		CryGUID _missionGuid)
		: playerId(_playerId)
		, inventoryId(_inventoryId)
		, type(_type)
		, entityGuid(_entityGuid)
		, missionGiverGuid(_missionGiverGuid)
		, missionGuid(_missionGuid)
	{
	}
	SWarehouseMultiMissionOrderQuery(const SWarehouseMultiMissionOrderQuery&) = default;
	SWarehouseMultiMissionOrderQuery(SWarehouseMultiMissionOrderQuery&&) = default;
	~SWarehouseMultiMissionOrderQuery() = default;
	SWarehouseMultiMissionOrderQuery& operator=(const SWarehouseMultiMissionOrderQuery&) = default;
	SWarehouseMultiMissionOrderQuery& operator=(SWarehouseMultiMissionOrderQuery&&) = default;

	EntityId playerId;
	std::set<uint32> locationIds;
	EntityId inventoryId;
	EWarehouseOrderType type = EWarehouseOrderType::UNDEFINED;
	CryGUID entityGuid;
	CryGUID missionGiverGuid;
	CryGUID missionGuid;
};

struct SWarehouseVehicleOrderQuery
{
	SWarehouseVehicleOrderQuery() = default;
	SWarehouseVehicleOrderQuery(EntityId _playerId, uint32 _locationId, const std::vector<EntityId>& _vehicleIds)
		: playerId(_playerId)
		, locationId(_locationId)
		, vehicleIds(_vehicleIds)
	{
	}
	SWarehouseVehicleOrderQuery(const SWarehouseVehicleOrderQuery&) = default;
	SWarehouseVehicleOrderQuery(SWarehouseVehicleOrderQuery&&) = default;
	~SWarehouseVehicleOrderQuery() = default;
	SWarehouseVehicleOrderQuery& operator=(const SWarehouseVehicleOrderQuery&) = default;
	SWarehouseVehicleOrderQuery& operator=(SWarehouseVehicleOrderQuery&&) = default;

	EntityId playerId;
	uint32 locationId = 0;
	std::vector<EntityId> vehicleIds;
};

struct SWarehouseStatusQuery
{
	SWarehouseStatusQuery() = default;
	SWarehouseStatusQuery(EntityId _playerId, uint32 _locationId, EntityId _vehicleId)
		: playerId(_playerId)
		, locationId(_locationId)
		, vehicleId(_vehicleId)
	{
	}
	explicit SWarehouseStatusQuery(const SWarehouseOrderStatus& status);

	EntityId playerId;
	uint32 locationId = 0;
	EntityId vehicleId;
};

struct SWarehouseRequestSuccessData
{
	using TLocationOrdersMap = VectorMap<uint32, VectorMap<EntityId, std::vector<SWarehouseOrder>>>;

	EWarehouseOrderResult state = EWarehouseOrderResult::Fail;
	uint64 warehouseRequestId = 0;
	std::map<EntityId, TLocationOrdersMap> orders;
};

struct SWarehouseGridBatchEntries
{
	explicit SWarehouseGridBatchEntries(EntityId _gridId)
		: gridId(_gridId)
	{
	}
	SWarehouseGridBatchEntries(const SWarehouseGridBatchEntries&) = default;
	SWarehouseGridBatchEntries(SWarehouseGridBatchEntries&&) = default;
	~SWarehouseGridBatchEntries() = default;
	SWarehouseGridBatchEntries& operator=(const SWarehouseGridBatchEntries&) = default;
	SWarehouseGridBatchEntries& operator=(SWarehouseGridBatchEntries&&) = default;

	EntityId gridId;
	std::vector<ContainerPacking::SItem*> gridEntries;
};

struct SWarehousePackingPlan
{
	int32 currentPackGridIdx = 0;
	int32 currentPackEntryIdx = 0;
	SCargoAmount batchSize;
	EntityId currentGridEntityId;
	std::vector<SWarehouseGridBatchEntries> currentBatchEntries;
	ContainerPacking::SPackingPlan currentPackingPlan;
};

struct SWarehouseUnpackingPlan
{
	int32 currentPackGridIdx = 0;
	int32 currentPackEntryIdx = 0;
	SCargoAmount batchSize;
	EntityId currentGridEntityId;
	std::vector<SWarehouseGridBatchEntries> currentBatchEntries;
	ContainerPacking::SUnpackingPlan currentUnpackingPlan;
};

struct SWarehousePlayerPackingStatus
{
	explicit SWarehousePlayerPackingStatus(std::vector<SWarehouseOrder>& _orders)
		: orderStatus(_orders)
	{
	}
	SWarehousePlayerPackingStatus(const SWarehousePlayerPackingStatus&) = default;
	SWarehousePlayerPackingStatus(SWarehousePlayerPackingStatus&&) = default;
	~SWarehousePlayerPackingStatus() = default;
	SWarehousePlayerPackingStatus& operator=(const SWarehousePlayerPackingStatus&) = default;
	SWarehousePlayerPackingStatus& operator=(SWarehousePlayerPackingStatus&&) = default;

	SWarehouseOrderStatus orderStatus;
	SWarehousePackingPlan packingPlan;
	SWarehouseUnpackingPlan unpackingPlan;
};

struct SCEvt_Warehouse_Auto_Order_Began
{
	SEventCallstack* m_pCallstack = nullptr;
	EntityId playerId;
	bool bSuccess = false;

	SCEvt_Warehouse_Auto_Order_Began(EntityId _playerId, bool _bSuccess)
		: playerId(_playerId)
		, bSuccess(_bSuccess)
	{
	}

	static EventID GetEventUniqueID();
	static EProfiledSubsystem s_eSubsystem;
};

struct SCEvt_Warehouse_Mission_Order_Finished
{
	SEventCallstack* m_pCallstack = nullptr;
	SWarehouseOrder order;

	explicit SCEvt_Warehouse_Mission_Order_Finished(const SWarehouseOrder& _order)
		: order(_order)
	{
	}

	static EventID GetEventUniqueID();
	static EProfiledSubsystem s_eSubsystem;
};

struct SCEvt_Warehouse_Mission_Order_Updated
{
	SEventCallstack* m_pCallstack = nullptr;
	SWarehouseOrder order;

	explicit SCEvt_Warehouse_Mission_Order_Updated(const SWarehouseOrder& _order)
		: order(_order)
	{
	}

	static EventID GetEventUniqueID();
	static EProfiledSubsystem s_eSubsystem;
};

struct SCEvt_Warehouse_Order_Begin
{
	SEventCallstack* m_pCallstack = nullptr;
	EntityId playerId;
	uint32 locationId = 0;
	EntityId vehicleId;

	SCEvt_Warehouse_Order_Begin(EntityId _playerId, uint32 _locationId, EntityId _vehicleId)
		: playerId(_playerId)
		, locationId(_locationId)
		, vehicleId(_vehicleId)
	{
	}

	static EventID GetEventUniqueID();
	static EProfiledSubsystem s_eSubsystem;
};

struct SCEvt_Warehouse_Order_Finished
{
	SEventCallstack* m_pCallstack = nullptr;
	SWarehouseOrderStatus status;

	explicit SCEvt_Warehouse_Order_Finished(const SWarehouseOrderStatus& _status)
		: status(_status)
	{
	}

	static EventID GetEventUniqueID();
	static EProfiledSubsystem s_eSubsystem;
};

struct SCEvt_Warehouse_Order_Forfeit
{
	SEventCallstack* m_pCallstack = nullptr;
	EntityId playerId;
	uint32 locationId = 0;
	EntityId vehicleId;
	EWarehouseForfeitType type = EWarehouseForfeitType::WarnEntering;

	SCEvt_Warehouse_Order_Forfeit(EntityId _playerId, EWarehouseForfeitType _type)
		: playerId(_playerId)
		, type(_type)
	{
	}

	static EventID GetEventUniqueID();
	static EProfiledSubsystem s_eSubsystem;
};

struct SCEvt_Warehouse_Order_Stop
{
	SEventCallstack* m_pCallstack = nullptr;
	SWarehouseOrderStatus status;

	explicit SCEvt_Warehouse_Order_Stop(const SWarehouseOrderStatus& _status)
		: status(_status)
	{
	}

	static EventID GetEventUniqueID();
	static EProfiledSubsystem s_eSubsystem;
};

struct SCEvt_Warehouse_Order_Time_Update
{
	SEventCallstack* m_pCallstack = nullptr;
	SWarehouseOrderStatus status;

	explicit SCEvt_Warehouse_Order_Time_Update(const SWarehouseOrderStatus& _status)
		: status(_status)
	{
	}

	static EventID GetEventUniqueID();
	static EProfiledSubsystem s_eSubsystem;
};

struct IWarehouseManager
{
	using TLocationOrdersMap = VectorMap<uint32, VectorMap<EntityId, std::vector<SWarehouseOrder>>>;
	using TPlayerOrdersMap = std::map<EntityId, TLocationOrdersMap>;
	using TOrderResultCallback = CigFunction<void(EWarehouseOrderResult, uint64)>;
	using TVehicleOrdersCallback = CigFunction<void(EWarehouseOrderResult, uint64, std::vector<SWarehouseOrder>&&)>;
	using TPlayerOrdersCallback = CigFunction<void(EWarehouseOrderResult, uint64, TPlayerOrdersMap&&)>;

	struct SAutoOrderGroupTiming
	{
		CTimeValue beginTime;
		CTimeValue duration;
		CTimeValue finishTime;
	};

	static bool IsAutoOrderGroup(const std::vector<SWarehouseOrder>& orders);
	static SAutoOrderGroupTiming GetAutoOrderTimingInfo(const std::vector<SWarehouseOrder>& orders);
	static void RemoveStaleAutoOrders(std::vector<SWarehouseOrder>& orders);

	virtual const SGlobalCargoLoadingParams* GetGlobalCargoLoadingParams() const = 0;
	virtual CFreeFormVariable<TLocationOrdersMap>& GetOrderFreeFormVariable() = 0;
	virtual uint64 AsyncQueryVehicleOrders(const SWarehouseVehicleOrderQuery& query, TVehicleOrdersCallback&& callback) = 0;
	virtual CFuture<CigResult<SWarehouseRequestSuccessData, CigError>> AsyncQueryPlayerOrdersFuture(std::vector<EntityId>&& playerIds, uint64 requestId) = 0;
	virtual CFuture<CigResult<SWarehouseRequestSuccessData, CigError>> AsyncQueryPlayerDocumentOrdersFuture(std::vector<EntityId>&& playerIds, uint64 requestId) = 0;
	virtual uint64 AsyncQueryPlayerOrders(std::vector<EntityId>&& playerIds, TPlayerOrdersCallback&& callback) = 0;
	virtual uint64 AsyncQueryPlayerDocumentOrders(std::vector<EntityId>&& playerIds, TPlayerOrdersCallback&& callback) = 0;
	virtual uint64 AddOrders(std::vector<SWarehouseOrder>&& orders, TOrderResultCallback&& callback) = 0;
	virtual uint64 AddOrder(SWarehouseOrder&& order, TOrderResultCallback&& callback) = 0;
	virtual uint64 BeginOrder(SWarehouseStatusQuery& query, TOrderResultCallback&& callback) = 0;
	virtual void StopOrderStatus(const SWarehouseStatusQuery& query) = 0;
	virtual void UpdateVehicleOrderEntityCount(const SWarehouseOrderQuery& query, int32 deltaAmount) = 0;
	virtual void UpdateMissionOrderEntityCount(const SWarehouseMissionOrderQuery& query, int32 deltaAmount) = 0;
	virtual void UpdateMissionOrdersEntityCounts(SWarehouseMissionOrderQueryBatch&& queryBatch) = 0;
	virtual void CancelAllOrdersForStatus(const SWarehouseStatusQuery& query) = 0;
	virtual void CancelAllOrdersForPlayerLocation(EntityId playerId, uint32 locationId) = 0;
	virtual void CancelMissionOrder(const SWarehouseMissionOrderQuery& query, TOrderResultCallback&& callback) = 0;
	virtual void CancelAllMissionOrders(const SWarehouseMultiMissionOrderQuery& query, TOrderResultCallback&& callback) = 0;
	virtual void CancelAllMissionOrders(const SWarehouseMissionAllOrdersQuery& query, TOrderResultCallback&& callback) = 0;
	virtual void CancelAllOrdersForPlayer(EntityId playerId) = 0;
	virtual void CancelCallback(uint64 requestId) = 0;
	virtual void RegisterListener(EntityId playerId, TComponentPtr<IComponent> pComponent) = 0;
	virtual void UnregisterListener(EntityId playerId, TComponentPtr<IComponent> pComponent) = 0;
	virtual bool PlayerHasActiveOrder(EntityId playerId) const = 0;
	virtual void WithActivePlayerOrderStatus(EntityId playerId, CigTemporaryFunction<void(const SWarehouseOrderStatus&)>&& func) const = 0;
	virtual void PlayerExitedLocation(EntityId playerId, uint32 locationId) = 0;
	virtual void PlayerEnteredLocation(EntityId playerId, uint32 locationId) = 0;
	virtual void PlayerSpooledQuantum(EntityId playerId) = 0;
	virtual void PlayerDespooledQuantum(EntityId playerId) = 0;
	virtual void PlayerQuantumTraveled(EntityId playerId, uint32 locationId) = 0;
	virtual void VehicleDamaged(EntityId vehicleId, EntityId shooterId) = 0;
	virtual float GetLoadingAreaPerSCULoadRateInSeconds() const = 0;
	virtual float GetCargoBaseLoadRateInSeconds() const = 0;
	virtual float GetCargoBaseUnloadRateInSeconds() const = 0;
	virtual float GetCargoBoxLoadRateInSeconds(uint8 boxSize) const = 0;
	virtual float GetCargoBoxLoadRateInSeconds(CryGUID entityClassGUID) const = 0;
	virtual float GetCargoBoxUnloadRateInSeconds(uint8 boxSize) const = 0;
	virtual float GetCargoBoxUnloadRateInSeconds(CryGUID entityClassGUID) const = 0;
	virtual uint64 GetTotalCargoBoxLoadRateInSeconds(const std::map<uint8, uint64>& boxCounts) const = 0;
	virtual uint64 GetTotalCargoBoxUnloadRateInSeconds(const std::map<uint8, uint64>& boxCounts) const = 0;
	virtual void Debug_ClientRequestWarehouseOrder(SWarehouseOrder&& order, EWarehouseDebugAddMode mode) = 0;
	virtual void Debug_ClientRequestRemoveWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& entityGuid, EWarehouseOrderType orderType) = 0;
	virtual void Debug_ClientRequestRemoveAllWarehouseOrders() = 0;
	virtual void Debug_ClientRequestBeginWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& entityGuid, EWarehouseOrderType orderType) = 0;
	virtual void Debug_ClientRequestStopWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& entityGuid, EWarehouseOrderType orderType) = 0;
	virtual void Debug_ClientRequestWarehouseInventory() = 0;
	virtual void Debug_SetWarehouseInventory(TLocationOrdersMap&& orders) = 0;
	virtual TLocationOrdersMap& Debug_GetWarehouseInventory() = 0;
	virtual void Debug_CancelSingleOrder(const SWarehouseOrderQuery& query) = 0;
};
