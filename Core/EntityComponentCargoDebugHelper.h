#pragma once

#include <CigServices/Future.h>
#include <CryCore/Containers/CigFunction.h>
#include <CryCore/Containers/VectorMap.h>
#include <CryCore/Serialization/SerializedRemoteMethod.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/IComponent.h>
#include <CryEntitySystem/IComponentParams.h>
#include <CryEntitySystem/IEntity.h>
#include <ICIGCargoSystem/CargoSystemUtilities.h>
#include <ICIGCargoSystem/ICargoSystem.h>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <ICIGCargoSystem/IWarehouseManager.h>
#include <IGameDll/IInventoryContainerManager.h>
#include <Inventory/StowContext.h>
#include <map>
#include <utility>
#include <vector>

struct SCargoDebugHelperParams : public SDataCoreComponentParams
{
	virtual ~SCargoDebugHelperParams() override = default;

	static const char* TypeName() { return "CargoDebugHelperParams"; }
	virtual const char* GetTypeName() const override;
	static const CStringHash TypeNameHash();
	virtual const CStringHash GetTypeNameHash() const override;
	static const char* InheritsFromName() { return "DataForgeComponentParams"; }
	virtual const char* GetInheritsFromName() const override;
	static const CStringHash InheritsFromNameHash();
	virtual const CStringHash GetInheritsFromNameHash() const override;
	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad);
	virtual CIGInplaceTrie<EComponentTypeIndex>::SEntry GetComponentIdFromRecord() const override;
};

class CEntityComponentCargoDebugHelper : public IComponent
{
public:
	using TEntityResourceMap = std::map<EntityId, AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, VectorMap<SResourceWithQuality<CryGUID>, int64>>>;
	using TWarehouseInventory = VectorMap<uint32, VectorMap<EntityId, std::vector<SWarehouseOrder>>>;

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_ResourceContainerGetFreeFormValuesResponse
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentCargoDebugHelper*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_ResourceContainerGetFreeFormValuesResponse*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_Warehouse_Order_Begin
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentCargoDebugHelper*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_Warehouse_Order_Begin*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_Warehouse_Order_Stop
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentCargoDebugHelper*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_Warehouse_Order_Stop*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_Warehouse_Order_Finished
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentCargoDebugHelper*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_Warehouse_Order_Finished*>(pEvent));
		}
	};

	CEntityComponentCargoDebugHelper();
	virtual ~CEntityComponentCargoDebugHelper() override = default;

	static CIGInplaceTrie<EComponentTypeIndex>::SEntry GetUniqueComponentId()
	{
		static CIGInplaceTrie<EComponentTypeIndex>::SEntry s_componentTypeIndex = gEnv->pEntityComponentSystem->GetComponentId("EntityComponentCargoDebugHelper");
		return s_componentTypeIndex;
	}

	static CIGInplaceTrie<EComponentTypeIndex>::SEntry GetClassComponentId()
	{
		return GetUniqueComponentId();
	}

	static const char* GetComponentClassName()
	{
		return "EntityComponentCargoDebugHelper";
	}

	static void GetCompatibleComponentNames(std::vector<const char*, TempAllocator<const char*>>& compatibleNames)
	{
		compatibleNames.push_back("EntityComponentCargoDebugHelper");
	}

	static EProfiledSubsystem GetComponentSubSystem()
	{
		return PROFILE_GAME_COMPONENTS;
	}

	const SCargoDebugHelperParams& Params() const
	{
		return *static_cast<const SCargoDebugHelperParams*>(GetComponentParams());
	}

	bool HasParams() const
	{
		return GetComponentParams() != nullptr;
	}

	virtual EStringHandle GetProfileMarker_DONE() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("DONE (%s)", "EntityComponentCargoDebugHelper");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_Initialize() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("Initialize (%s)", "EntityComponentCargoDebugHelper");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_PostInitialize() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("PostInitialize (%s)", "EntityComponentCargoDebugHelper");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_RWES() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("RegisterWithExternalSystems (%s)", "EntityComponentCargoDebugHelper");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_SpawnBatchComplete() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("SpawnBatchComplete (%s)", "EntityComponentCargoDebugHelper");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_UFES() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("UnregisterFromExternalSystems (%s)", "EntityComponentCargoDebugHelper");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_Unregister() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("Unregister (%s)", "EntityComponentCargoDebugHelper");
		return s_profileMarker;
	}

	virtual bool IsCompatible(const CIGInplaceTrie<EComponentTypeIndex>::SEntry& componentId) const override
	{
		if (componentId == GetUniqueComponentId())
		{
			return true;
		}
		return IComponent::IsCompatible(componentId);
	}

	virtual EProfiledSubsystem GetSubSystem() const override { return PROFILE_GAME_COMPONENTS; }

	virtual SComponentEventHandlerFunction __RegisterEventHandler0__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_ResourceContainerGetFreeFormValuesResponse<const CEntityComponentCargoDebugHelper&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_PreUpdate;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_ResourceContainerGetFreeFormValuesResponse::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_ResourceContainerGetFreeFormValuesResponse";
		handlerFunction.Apply(EAuthorityPolicy::LocalAuthority);
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler1__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_Warehouse_Order_Begin<const CEntityComponentCargoDebugHelper&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_PreUpdate;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_Warehouse_Order_Begin::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_Warehouse_Order_Begin";
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler2__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_Warehouse_Order_Stop<const CEntityComponentCargoDebugHelper&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_PreUpdate;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_Warehouse_Order_Stop::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_Warehouse_Order_Stop";
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler3__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_Warehouse_Order_Finished<const CEntityComponentCargoDebugHelper&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_PreUpdate;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_Warehouse_Order_Finished::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_Warehouse_Order_Finished";
		return handlerFunction;
	}

	virtual void UnregisterFromExternalSystems() override;
	virtual void PostInitialize() override;

	void HandleComponentEvent(const SCEvt_ResourceContainerGetFreeFormValuesResponse& evt)
	{
		m_rmClRequestEntityResources(TEntityResourceMap(evt.values));
	}

	void HandleComponentEvent(const SCEvt_Warehouse_Order_Begin& evt);
	void HandleComponentEvent(const SCEvt_Warehouse_Order_Stop& evt);
	void HandleComponentEvent(const SCEvt_Warehouse_Order_Finished& evt);

	void RefreshPlayerVehicleListInfo(bool bForce)
	{
		m_rmSvRequestPlayerVehicleList(bForce);
	}

	void RequestAddResources(EntityId vehicleId, int64 amount, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode, EntityId legalOwnerId)
	{
		m_rmSvRequestAddResources(vehicleId, legalOwnerId, amount, resourceGuid, addMode);
	}

	void RequestCreateServerEntities(EntityId vehicleId, std::vector<std::pair<CryGUID, uint32>>&& items, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode, EntityId legalOwnerId)
	{
		m_rmSvRequestCreateEntities(vehicleId, legalOwnerId, std::move(items), resourceGuid, addMode);
	}

	void RequestRemoveResources(EntityId vehicleId, int64 amount, const CryGUID& resourceGuid, ECargoDebugRequestMode removeMode, EntityId legalOwnerId)
	{
		m_rmSvRequestRemoveResources(vehicleId, legalOwnerId, amount, resourceGuid, removeMode);
	}

	void RequestDestroyServerEntities(EntityId vehicleId, std::vector<std::pair<CryGUID, uint32>>&& items, ECargoDebugRequestMode removeMode)
	{
		m_rmSvRequestDestroyEntities(vehicleId, std::move(items), removeMode);
	}

	void RequestModifyServerEntities(EntityId vehicleId, VectorMap<EntityId, std::vector<std::pair<CryGUID, int64>>>&& entityResources)
	{
		m_rmSvRequestModifyEntities(vehicleId, std::move(entityResources));
	}

	void RequestEntityResources(EntityId vehicleId, std::vector<std::pair<CryGUID, EntityId>>&& entities)
	{
		m_rmSvRequestEntityResources(vehicleId, std::move(entities));
	}

	void RequestWarehouseOrder(SWarehouseOrder&& order, EWarehouseDebugAddMode addMode)
	{
		m_rmSvRequestWarehouseOrder(std::move(order), addMode);
	}

	void RequestRemoveWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType orderType)
	{
		m_rmSvRequestRemoveWarehouseOrder(locationId, vehicleId, resourceGuid, orderType);
	}

	void RequestRemoveAllWarehouseOrders()
	{
		m_rmSvRequestRemoveAllWarehouseOrders();
	}

	void RequestBeginWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType orderType)
	{
		m_rmSvRequestBeginWarehouseOrder(locationId, vehicleId, resourceGuid, orderType);
	}

	void RequestStopWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType orderType)
	{
		m_rmSvRequestStopWarehouseOrder(locationId, vehicleId, resourceGuid, orderType);
	}

	void RequestWarehouseInventory()
	{
		m_rmSvRequestWarehouseInventory();
	}

	void RequestOpenLoadingPlatform(EntityId loadingPlatformId)
	{
		m_rmSvRequestOpenLoadingPlatform(loadingPlatformId);
	}

	void RequestCloseLoadingPlatform(EntityId loadingPlatformId)
	{
		m_rmSvRequestCloseLoadingPlatform(loadingPlatformId);
	}

	void RequestSpawnVehicleInLoadingPlatform(EntityId manager, const char* vehicleSpawnName, EntityId landingArea, EntityId actorEntity)
	{
		m_rmSvRequestSpawnVehicleInLoadingPlatform(manager, CryStringT<char>(vehicleSpawnName), landingArea, actorEntity);
	}

private:
	void SvRequestAddResources(EntityId vehicleId, EntityId legalOwnerId, int64 amount, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode);
	void SvRequestCreateEntities(EntityId vehicleId, EntityId legalOwnerId, std::vector<std::pair<CryGUID, uint32>>&& items, const CryGUID& resourceGuid, ECargoDebugRequestMode addMode);
	void SvRequestRemoveResources(EntityId vehicleId, EntityId playerId, int64 amount, const CryGUID& resourceGUID, ECargoDebugRequestMode removeMode);
	void SvRequestDestroyEntities(EntityId vehicleId, std::vector<std::pair<CryGUID, uint32>>&& items, ECargoDebugRequestMode removeMode);
	void SvRequestModifyEntities(EntityId vehicleId, VectorMap<EntityId, std::vector<std::pair<CryGUID, int64>>>&& entityResources);
	void SvRequestPlayerVehicleList(bool bForce);
	void OnVehicleQueryResponse(std::vector<SStowContext>&& vehicleData);
	void ClResponsePlayerVehicleList(EInventoryContainerRequestResult result, std::vector<SStowContext>&& data, std::vector<SDebugVehicleExtraData>&& extraData);
	void SvRequestEntityResources(EntityId vehicle, std::vector<std::pair<CryGUID, EntityId>> entities);
	void ClResponseEntityResources(TEntityResourceMap entityResources);
	void SvRequestWarehouseOrder(SWarehouseOrder&& order, EWarehouseDebugAddMode addMode);
	void SvRequestRemoveWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType type);
	void SvRequestRemoveAllWarehouseOrders();
	void SvRequestBeginWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType type);
	void SvRequestStopWarehouseOrder(uint32 locationId, EntityId vehicleId, const CryGUID& resourceGuid, EWarehouseOrderType type);
	void SvRequestWarehouseInventory();
	void ClResponseWarehouseInventory(TWarehouseInventory orders);
	void SvRequestOpenLoadingPlatform(EntityId loadingPlatformId);
	void SvRequestCloseLoadingPlatform(EntityId loadingPlatformId);
	void SvRequestSpawnVehicleInLoadingPlatform(EntityId manager, CryStringT<char> vehicleSpawnName, EntityId landingArea, EntityId actorEntity);

	CSerializedRemoteMethod<void(EntityId, EntityId, int64, const CryGUID&, ECargoDebugRequestMode)> m_rmSvRequestAddResources;
	CSerializedRemoteMethod<void(EntityId, EntityId, std::vector<std::pair<CryGUID, uint32>>&&, const CryGUID&, ECargoDebugRequestMode)> m_rmSvRequestCreateEntities;
	CSerializedRemoteMethod<void(EntityId, EntityId, int64, const CryGUID&, ECargoDebugRequestMode)> m_rmSvRequestRemoveResources;
	CSerializedRemoteMethod<void(EntityId, std::vector<std::pair<CryGUID, uint32>>&&, ECargoDebugRequestMode)> m_rmSvRequestDestroyEntities;
	CSerializedRemoteMethod<void(EntityId, VectorMap<EntityId, std::vector<std::pair<CryGUID, int64>>>&&)> m_rmSvRequestModifyEntities;
	CSerializedRemoteMethod<void(bool)> m_rmSvRequestPlayerVehicleList;
	CSerializedRemoteMethod<void(EInventoryContainerRequestResult, std::vector<SStowContext>&&, std::vector<SDebugVehicleExtraData>)> m_rmClRequestPlayerVehicleList;
	CSerializedRemoteMethod<void(EntityId, std::vector<std::pair<CryGUID, EntityId>>)> m_rmSvRequestEntityResources;
	CSerializedRemoteMethod<void(TEntityResourceMap)> m_rmClRequestEntityResources;
	CSerializedRemoteMethod<void(SWarehouseOrder&&, EWarehouseDebugAddMode)> m_rmSvRequestWarehouseOrder;
	CSerializedRemoteMethod<void(uint32, EntityId, const CryGUID&, EWarehouseOrderType)> m_rmSvRequestRemoveWarehouseOrder;
	CSerializedRemoteMethod<void()> m_rmSvRequestRemoveAllWarehouseOrders;
	CSerializedRemoteMethod<void(uint32, EntityId, const CryGUID&, EWarehouseOrderType)> m_rmSvRequestBeginWarehouseOrder;
	CSerializedRemoteMethod<void(uint32, EntityId, const CryGUID&, EWarehouseOrderType)> m_rmSvRequestStopWarehouseOrder;
	CSerializedRemoteMethod<void()> m_rmSvRequestWarehouseInventory;
	CSerializedRemoteMethod<void(TWarehouseInventory)> m_rmClResponseWarehouseInventory;
	CSerializedRemoteMethod<void(EntityId)> m_rmSvRequestOpenLoadingPlatform;
	CSerializedRemoteMethod<void(EntityId)> m_rmSvRequestCloseLoadingPlatform;
	CSerializedRemoteMethod<void(EntityId, CryStringT<char>, EntityId, EntityId)> m_rmSvRequestSpawnVehicleInLoadingPlatform;
	bool m_requestInProgress = false;
	CFutureHandle m_vehicleRequest;
};
