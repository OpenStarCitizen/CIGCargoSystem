#pragma once

#include <ContainerPacking/ContainerPacking.h>
#include <CryCore/Allocators/TempAllocator.h>
#include <CryCore/Containers/AccumulatingMap.h>
#include <CryCore/Containers/CigFunction.h>
#include <CryCore/Containers/VectorMap.h>
#include <CryCore/CryGUID.h>
#include <CryEntitySystem/EntityId.h>
#include <CryEntitySystem/IComponentEvent.h>
#include <EntityGraph/PersistentEntityData.h>
#include <ICIGCargoSystem/CargoUnits.h>
#include <ICIGCargoSystem/Defs/CargoSystem_def.inl>
#include <ICIGCargoSystem/ICIGCargoSystemCVars.h>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <IGameDll/IInventoryContainerManager.h>
#include <eastl/vector.h>
#include <map>
#include <memory>
#include <utility>
#include <vector>

struct IContainerPacking;
struct IEntityClass;
struct IEntitySnapshot;
struct IWarehouseManager;
struct SEntityCreationParams;
struct SInventoryId;
struct SStowContext;
template<typename T>
class CFreeFormVariable;
namespace EHintEventType
{
	enum Enum : int32;
}

struct ICargoSystem
{
	using TResourceValueMap = AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, VectorMap<SResourceWithQuality<CryGUID>, int64>>;
	using TEntityResourceMaps = std::map<EntityId, TResourceValueMap>;
	using TOcclusionMap = std::map<EntityId, std::vector<SGridBox>>;

	struct SGridItemCreationParams
	{
		SGridItemCreationParams(
			const CryGUID& classGUID,
			CigFunction<void(SEntityCreationParams&, std::shared_ptr<IEntitySnapshot>&)>&& paramsCB,
			uint32 count)
			: entityClassGUID(classGUID)
			, createParamsCB(std::move(paramsCB))
			, quantity(count)
		{
		}

		SGridItemCreationParams(const SGridItemCreationParams&) = default;
		SGridItemCreationParams(SGridItemCreationParams&&) = default;
		~SGridItemCreationParams() = default;
		SGridItemCreationParams& operator=(const SGridItemCreationParams&) = default;
		SGridItemCreationParams& operator=(SGridItemCreationParams&&) = default;

		CryGUID entityClassGUID;
		CigFunction<void(SEntityCreationParams&, std::shared_ptr<IEntitySnapshot>&)> createParamsCB;
		uint32 quantity = 0;
	};

	struct SResourceQuantityEntry
	{
		SResourceWithQuality<CryGUID> resourceInstance;
		SCargoAmount quantity;
	};

	struct SEntityClassQuantityEntry
	{
		CryGUID entityClassGUID;
		int32 quantity = 0;
		CryGUID missionId;
	};

	struct SSellingResourceQuantityEntry
	{
		CryGUID resourceClassGUID;
		EntityId legalOwnerId;
		SCargoAmount quantity;
	};

	virtual ~ICargoSystem() = default;

	virtual void DataCore_PostInitialize() = 0;
	virtual void CompleteInit() = 0;
	virtual void Initialize() = 0;
	virtual void Update() = 0;
	virtual void DebugGuiUpdate() = 0;
	virtual const SCargoDebugCVars& GetCVars() const = 0;
	virtual CFreeFormVariable<SResourceCrcState>& GetFreeFormValueMap() = 0;
	virtual IWarehouseManager& GetWarehouseManager() = 0;
	virtual const IContainerPacking& GetContainerPacking() const = 0;
	virtual void RegisterResources() = 0;
	virtual void RegisterVehicleDefaultCargo() = 0;
	virtual CryGUID FindResource(uint32 resourceCRC) const = 0;
	virtual SCargoAmount FindShipDefaultCargoCapacity(const IEntityClass* pEntityClass) const = 0;
	virtual uint64 AsyncGetCargo_DGS(
		const EntityId entityId,
		CigFunction<void(uint64, EInventoryContainerRequestResult, std::vector<EntityId>&&, std::vector<SInventoryContainerManagerData>&&, TOcclusionMap&&, std::vector<EntityGraph::SPersistentEntityData>&&)>&& callback) = 0;
	virtual uint64 AsyncGetCargo_Client(
		const EntityId entityId,
		CigFunction<void(uint64, EInventoryContainerRequestResult, std::vector<EntityId>&&, std::vector<SInventoryContainerManagerData>&&, TOcclusionMap&&, std::vector<EntityGraph::SPersistentEntityData>&&, SCargoAmount, SCargoAmount, SCargoAmount)>&& callback) = 0;
	virtual uint64 AsyncGetTotalCargoCapacityAndOccupancy(
		const EntityId parentEntityId,
		CigFunction<void(uint64, ECargoQueryCapacityResult, const SCargoAmount&, const SCargoAmount&, const SCargoAmount&, std::vector<EntityGraph::SPersistentEntityData>&&, std::vector<SGridCapacityAndOccupancy>&&)>&& callback) = 0;
	virtual uint64 AsyncAddResourcesToCargoGrids_DGS(
		const EntityId parentEntityId,
		const EntityId legalOwnerId,
		std::vector<SResourceQuantityEntry>&& addedResources,
		CigFunction<void(uint64, ECargoAddResourcesResult)>&& callback) = 0;
	virtual uint64 AsyncRemoveResourcesFromCargoGrids_DGS(
		const EntityId parentEntityId,
		std::vector<SSellingResourceQuantityEntry>&& removedResources,
		const SInventoryId& affectedInventoryId,
		eastl::vector<EntityId>&& ownerIdAuthorizationList,
		CigMoveOnlyFunction<void(uint64, ECargoRemoveResourcesResult)>&& callback) = 0;
	virtual uint64 AsyncRemoveCargo_DGS(
		const EntityId parentEntityId,
		std::vector<SSellingResourceQuantityEntry>&& removedResources,
		std::vector<EntityId>&& looseCargoEntityIds,
		const SInventoryId& affectedInventoryId,
		eastl::vector<EntityId>&& ownerIdAuthorizationList,
		CigMoveOnlyFunction<void(uint64, ECargoRemoveResourcesResult)>&& callback) = 0;
	virtual uint64 AsyncRemoveCargo_DGS(
		const EntityId parentEntityId,
		std::vector<SEntityClassQuantityEntry>&& removedEntityClassEntries,
		std::vector<EntityId>&& looseCargoEntityIds,
		const SInventoryId& affectedInventoryId,
		eastl::vector<EntityId>&& ownerIdAuthorizationList,
		CigMoveOnlyFunction<void(uint64, ECargoRemoveResourcesResult)>&& callback) = 0;
	virtual uint64 AsyncRemoveCargo_DGS(
		const EntityId parentEntityId,
		std::vector<EntityId>&& removedEntityIdEntries,
		CigMoveOnlyFunction<void(uint64, ECargoRemoveResourcesResult)>&& callback) = 0;
	virtual uint64 AsyncCreateGridItemsToEntity(
		const EntityId entityId,
		const EntityId legalOwnerId,
		std::vector<SGridItemCreationParams>&& items,
		CigFunction<void(uint64, EInventoryContainerRequestResult, std::vector<SGridItemCreationParams>&&, std::vector<std::vector<EntityId>>&&)>&& callback) = 0;
	virtual uint64 AsyncDestroyGridItemsFromEntity(
		const EntityId entityId,
		CigFunction<bool(const SInventoryContainerGridItem&)>&& removalPredicate,
		CigFunction<void(uint64, EInventoryContainerRequestResult)>&& callback) = 0;
	virtual void CancelRequest(uint64 requestId) = 0;
	virtual void SendCargoHintToPlayer(EntityId playerId, EHintEventType::Enum type) const = 0;
	virtual ECargoPackingResult InitializeCargoPackingPlan(
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const std::vector<SGridCapacityAndOccupancy>& gridData,
		ContainerPacking::SPackingPlan& packingPlan) const = 0;
	virtual ECargoPackingResult GenerateCargoPackingPlan(
		std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>>& pendingEntries,
		ContainerPacking::SPackingPlan& packingPlan) const = 0;
	virtual std::vector<SDebugPlayerVehicleInfo>& Debug_GetPlayerVehicleListInfo() const = 0;
	virtual void Debug_SetPlayerVehicleListInfo(
		EInventoryContainerRequestResult result,
		std::vector<SStowContext>&& entityData,
		std::vector<SDebugVehicleExtraData>&& extraData) = 0;
	virtual void Debug_ClientRequestAddResources(
		EntityId vehicleId,
		uint32 amount,
		const CryGUID& resourceGuid,
		ECargoDebugRequestMode addMode,
		EntityId legalOwnerId) = 0;
	virtual void Debug_ClientRequestRemoveResources(
		EntityId vehicleId,
		uint32 amount,
		const CryGUID& resourceGuid,
		ECargoDebugRequestMode removeMode,
		EntityId legalOwnerId) = 0;
	virtual void Debug_ClientRequestCreateEntities(
		EntityId vehicleId,
		std::vector<std::pair<CryGUID, uint32>>&& items,
		const CryGUID& resourceGuid,
		ECargoDebugRequestMode addMode,
		EntityId legalOwnerId) = 0;
	virtual void Debug_ClientRequestDestroyEntities(
		EntityId vehicleId,
		std::vector<std::pair<CryGUID, uint32>>&& items,
		ECargoDebugRequestMode removeMode) = 0;
	virtual void Debug_ClientRequestModifyResourceEntities(
		EntityId vehicleId,
		VectorMap<EntityId, std::vector<std::pair<CryGUID, int64>>>&& entityResources) = 0;
	virtual void Debug_ClientRefreshPlayerVehicleListInfo(bool bForce) = 0;
	virtual void Debug_ClientRefreshEntityResources(
		EntityId vehicleId,
		std::vector<std::pair<CryGUID, EntityId>>&& entities,
		bool bForce) = 0;
	virtual TEntityResourceMaps& Debug_GetEntityResources() const = 0;
	virtual void Debug_SetEntityResources(TEntityResourceMaps&& entityResources) = 0;
	virtual void Debug_RequestOpenLoadingPlatform(EntityId platform) const = 0;
	virtual void Debug_RequestCloseLoadingPlatform(EntityId platform) const = 0;
	virtual void Debug_RequestSpawnShip(
		EntityId managerId,
		const char* vehicleSpawnName,
		EntityId landingArea,
		EntityId actorEntity) const = 0;

protected:
	friend class CEntityComponentCargoInterface;
	friend class CEntityComponentResourceContainer;

	virtual void GetCargoResponse_Client(
		uint64 requestId,
		EInventoryContainerRequestResult result,
		std::vector<EntityId>&& containerIds,
		std::vector<SInventoryContainerManagerData>&& data,
		TOcclusionMap&& occlusionMap,
		std::vector<EntityGraph::SPersistentEntityData>&& looseContainerData,
		SCargoAmount capacity,
		SCargoAmount occupancyRaw,
		SCargoAmount occupancyEffective) = 0;
	virtual IEntityComponentResourceContainer::SGlobalState* GetResourceContainerGlobalState() const = 0;
	virtual void QueueDeferredCallback(CigMoveOnlyFunction<void(int)>&& deferredCallback, const uint32 frameDelay) = 0;
};
