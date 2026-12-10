#pragma once

#include <CryCore/Containers/CigFunction.h>
#include <CryCore/Events/EventBase.h>
#include <CryCore/Events/Vehicle/General.h>
#include <CryCore/Serialization/SerializedRemoteMethod.h>
#include <CryCore/Serialization/SerializedVariable.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/IComponent.h>
#include <CryEntitySystem/IComponentParams.h>
#include <CryEntitySystem/IEntity.h>
#include <EntityGraph/PersistentEntityData.h>
#include <ICIGCargoSystem/CargoUnits.h>
#include <ICIGCargoSystem/ICargoSystem.h>
#include <ICIGCargoSystem/IWarehouseManager.h>
#include <IGameDll/IInventoryContainerManager.h>
#include <map>
#include <vector>

struct SGlobalCargoLoadingParams;

struct SCEvt_Cargo_GetRequest_Client
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core\\EntityComponentCargoInterface.h", 0x1Bu);
		}
		return s_idx;
	}

	static inline EProfiledSubsystem s_eSubsystem = static_cast<EProfiledSubsystem>(255);

	SEventCallstack* m_pCallstack = nullptr;
	uint64 requestId = 0;
	EntityId vehicleId;
};

struct SCEvt_Cargo_Hint
{
	SCEvt_Cargo_Hint() = default;
	explicit SCEvt_Cargo_Hint(int32 type)
		: eventType(type)
	{
	}

	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CIGCargoSystem\\Core\\EntityComponentCargoInterface.h", 0x27u);
		}
		return s_idx;
	}

	static inline EProfiledSubsystem s_eSubsystem = static_cast<EProfiledSubsystem>(255);

	SEventCallstack* m_pCallstack = nullptr;
	int32 eventType = 0;
};

struct SCargoInterfaceParams : public SDataCoreComponentParams
{
	virtual ~SCargoInterfaceParams() override = default;

	static const char* TypeName() { return "CargoInterfaceParams"; }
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

class CEntityComponentCargoInterface : public IComponent
{
public:
	struct SLoadingCargoRevokedWarningActive
	{
		EntityId vehicleId;
		bool active = false;
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_Cargo_GetRequest_Client
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentCargoInterface*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_Cargo_GetRequest_Client*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_Cargo_Hint
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentCargoInterface*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_Cargo_Hint*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_Warehouse_Order_Forfeit
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentCargoInterface*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_Warehouse_Order_Forfeit*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSVI_Vehicle_OnSetDriver
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentCargoInterface*>(pComponent)->HandleComponentEvent(*static_cast<const SVI_Vehicle_OnSetDriver*>(pEvent));
		}
	};

	CEntityComponentCargoInterface();
	virtual ~CEntityComponentCargoInterface() override = default;

	static CIGInplaceTrie<EComponentTypeIndex>::SEntry GetUniqueComponentId()
	{
		static CIGInplaceTrie<EComponentTypeIndex>::SEntry s_componentTypeIndex = gEnv->pEntityComponentSystem->GetComponentId("EntityComponentCargoInterface");
		return s_componentTypeIndex;
	}

	static CIGInplaceTrie<EComponentTypeIndex>::SEntry GetClassComponentId()
	{
		return GetUniqueComponentId();
	}

	static const char* GetComponentClassName()
	{
		return "EntityComponentCargoInterface";
	}

	static void GetCompatibleComponentNames(std::vector<const char*, TempAllocator<const char*>>& compatibleNames)
	{
		compatibleNames.push_back("EntityComponentCargoInterface");
	}

	static EProfiledSubsystem GetComponentSubSystem()
	{
		return PROFILE_GAME_COMPONENTS;
	}

	const SCargoInterfaceParams& Params() const
	{
		return *static_cast<const SCargoInterfaceParams*>(GetComponentParams());
	}

	bool HasParams() const
	{
		return GetComponentParams() != nullptr;
	}

	virtual EStringHandle GetProfileMarker_DONE() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("DONE (%s)", "EntityComponentCargoInterface");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_Initialize() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("Initialize (%s)", "EntityComponentCargoInterface");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_PostInitialize() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("PostInitialize (%s)", "EntityComponentCargoInterface");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_RWES() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("RegisterWithExternalSystems (%s)", "EntityComponentCargoInterface");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_SpawnBatchComplete() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("SpawnBatchComplete (%s)", "EntityComponentCargoInterface");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_UFES() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("UnregisterFromExternalSystems (%s)", "EntityComponentCargoInterface");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_Unregister() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("Unregister (%s)", "EntityComponentCargoInterface");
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
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_Cargo_GetRequest_Client<const CEntityComponentCargoInterface&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_Update;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_Cargo_GetRequest_Client::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_Cargo_GetRequest_Client";
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler1__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_Cargo_Hint<const CEntityComponentCargoInterface&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_Update;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_Cargo_Hint::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_Cargo_Hint";
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler2__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_Warehouse_Order_Forfeit<const CEntityComponentCargoInterface&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_Update;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_Warehouse_Order_Forfeit::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_Warehouse_Order_Forfeit";
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler3__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSVI_Vehicle_OnSetDriver<const CEntityComponentCargoInterface&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_Update;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SVI_Vehicle_OnSetDriver::GetEventUniqueID();
		handlerFunction.sEventType = "SVI_Vehicle_OnSetDriver";
		return handlerFunction;
	}

	virtual void PostInitialize() override;

	void HandleComponentEvent(const SCEvt_Cargo_GetRequest_Client& evt)
	{
		m_rmSvRequestInventory(evt.requestId, evt.vehicleId);
	}

	void HandleComponentEvent(const SCEvt_Cargo_Hint& evt)
	{
		m_rmClCargoHint(evt.eventType);
	}

	void HandleComponentEvent(const SCEvt_Warehouse_Order_Forfeit& evt);

	void HandleComponentEvent(const SVI_Vehicle_OnSetDriver& evt)
	{
		if (!evt.pVehicle)
		{
			return;
		}
		if (evt.pVehicle->IsRemoving())
		{
			return;
		}
		m_serverLoadingAreaCargoRevokedWarningActive.Write().vehicleId = evt.pVehicle->GetId();
	}

	static void SendCargoHintToPlayer(EntityId playerId, EHintEventType::Enum type);

private:
	void SvRequestInventory(uint64 requestId, EntityId vehicleId);
	void ClRequestInventory(uint64 requestId, EInventoryContainerRequestResult result, std::vector<EntityId>&& containerIds, std::vector<SInventoryContainerManagerData>&& data, std::map<EntityId, std::vector<SGridBox>>&& occlusions, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerData, SCargoAmount capacity, SCargoAmount occupancyRaw, SCargoAmount occupancyEffective);
	void ClCargoHint(int32 type);
	void ClSendCargoStatusNotification(EWarehouseForfeitType forfeitType, EntityId playerId);
	void OnSetLoadingAreaCargoRevokedWarningActive();

	CSerializedRemoteMethod<void(uint64, EntityId)> m_rmSvRequestInventory;
	CSerializedRemoteMethod<void(uint64, EInventoryContainerRequestResult, std::vector<EntityId>&&, std::vector<SInventoryContainerManagerData>&&, std::map<EntityId, std::vector<SGridBox>>&&, std::vector<EntityGraph::SPersistentEntityData>&&, SCargoAmount, SCargoAmount, SCargoAmount)> m_rmClRequestInventory;
	CSerializedRemoteMethod<void(int32)> m_rmClCargoHint;
	CSerializedRemoteMethod<void(EWarehouseForfeitType, EntityId)> m_rmClSendCargoStatusNotification;
	CSerializedVariable<SLoadingCargoRevokedWarningActive> m_serverLoadingAreaCargoRevokedWarningActive;
	const SGlobalCargoLoadingParams* m_pLoadingParams = nullptr;
};
