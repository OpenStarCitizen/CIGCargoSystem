#pragma once

#include <CryCore/Containers/CigFunction.h>
#include <CryCore/Containers/VectorMap.h>
#include <CryCore/Events/Network/NetworkEvents.h>
#include <CryCore/FixedString.h>
#include <CryCore/Math/Cry_Vector2.h>
#include <CryCore/Multithreading/CryThread.h>
#include <CryCore/Serialization/SerializedRemoteMethod.h>
#include <CryCore/Serialization/SerializedVariable.h>
#include <CryEntitySystem/IComponent.h>
#include <CryEntitySystem/IEntity.h>
#include <CryEntitySystem/IEntityCreationBatch.h>
#include <CryEntitySystem/IEntitySnapshot.h>
#include <CrySystem/IConsole.h>
#include <DistributedLock/IDistributedLockManager.h>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <memory>
#include <vector>

struct SEntityCreationParams;
struct SEntityEvent;
struct SEntityUpdateContext;
struct SResourceContainerParams;

class CEntityComponentResourceContainer : public IEntityComponentResourceContainer
{
public:
	template <typename TComponent>
	struct SComponentDebugThunk__RegisterDebugUpdate__
	{
		static void Invoke(IComponent* pThis, Vec2& rScreenPos, const SEntityUpdateContext& rContext)
		{
			static_cast<CEntityComponentResourceContainer*>(pThis)->DebugUpdate(rScreenPos, rContext);
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_ResourceContainerModifySerializedValueMapRequest
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentResourceContainer*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_ResourceContainerModifySerializedValueMapRequest*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_ResourceContainerModifySerializedValueMapForceRequest
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentResourceContainer*>(pComponent)->HandleComponentEvent(*static_cast<const IEntityComponentResourceContainer::SCEvt_ResourceContainerModifySerializedValueMapForceRequest*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_ResourceContainerUnregister
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentResourceContainer*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_ResourceContainerUnregister*>(pEvent));
		}
	};

	template <typename TComponent>
	struct CreateEventHandlerThunkSCEvt_OnAuthorityChanged
	{
		static void Invoke(IComponent* pComponent, const void* pEvent)
		{
			static_cast<CEntityComponentResourceContainer*>(pComponent)->HandleComponentEvent(*static_cast<const SCEvt_OnAuthorityChanged*>(pEvent));
		}
	};

	static CIGInplaceTrie<EComponentTypeIndex>::SEntry GetUniqueComponentId()
	{
		static CIGInplaceTrie<EComponentTypeIndex>::SEntry s_componentTypeIndex = gEnv->pEntityComponentSystem->GetComponentId("EntityComponentResourceContainer");
		return s_componentTypeIndex;
	}

	static CIGInplaceTrie<EComponentTypeIndex>::SEntry GetClassComponentId()
	{
		static CIGInplaceTrie<EComponentTypeIndex>::SEntry s_componentTypeIndex = gEnv->pEntityComponentSystem->GetComponentId("EntityComponentResourceContainer");
		return s_componentTypeIndex;
	}

	static const char* GetComponentClassName()
	{
		return "EntityComponentResourceContainer";
	}

	static void GetCompatibleComponentNames(std::vector<const char*, TempAllocator<const char*>>& names)
	{
		names.push_back(GetComponentClassName());
		IEntityComponentResourceContainer::GetCompatibleComponentNames(names);
	}

	static EProfiledSubsystem GetComponentSubSystem()
	{
		return PROFILE_ENTITY;
	}

	virtual bool IsCompatible(const CIGInplaceTrie<EComponentTypeIndex>::SEntry& componentId) const override
	{
		if (componentId == GetUniqueComponentId())
		{
			return true;
		}
		if (componentId == IEntityComponentResourceContainer::GetUniqueComponentId())
		{
			return true;
		}
		return IComponent::IsCompatible(componentId);
	}

	virtual EStringHandle GetProfileMarker_RWES() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("RegisterWithExternalSystems (%s)", "EntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_UFES() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("UnregisterFromExternalSystems (%s)", "EntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EProfiledSubsystem GetSubSystem() const override
	{
		return PROFILE_ENTITY;
	}

	virtual EStringHandle GetProfileMarker_Unregister() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("Unregister (%s)", "EntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_DONE() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("DONE (%s)", "EntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_Initialize() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("Initialize (%s)", "EntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_PostInitialize() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("PostInitialize (%s)", "EntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_SpawnBatchComplete() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("SpawnBatchComplete (%s)", "EntityComponentResourceContainer");
		return s_profileMarker;
	}

	const SResourceContainerParams& Params() const
	{
		return *static_cast<const SResourceContainerParams*>(GetDataCoreParams());
	}

	bool HasParams() const
	{
		return GetDataCoreParams() != nullptr;
	}

	virtual uint64 GetEventSubscriptions() const override;
	virtual void ProcessEvent(SEntityEvent& event) override;

	virtual void __RegisterDebugUpdate__(SComponentDebugUpdateFunction& rFunction) const override
	{
		rFunction.pThunk = &SComponentDebugThunk__RegisterDebugUpdate__<CEntityComponentResourceContainer>::Invoke;
		SComponentDebugCvar debugCvar("i_debug_resource_container");
		rFunction.Apply(debugCvar);
	}

	void DebugUpdate(Vec2& rScreenPos, const SEntityUpdateContext& rContext);
	bool DebugIsHighlighted() const;
	virtual void DebugSendRemoteValueMap(TResourceValueMap& valueMap) const override;
	static void DebugSetResourceForHighlighted(IConsoleCmdArgs* pArgs);

	static void RegisterCVars();
	static void UnregisterCVars();

	CEntityComponentResourceContainer();
	virtual ~CEntityComponentResourceContainer() override;

	static void PrepareEntityCreation(
		const SEntityCreationParams& creationParams,
		std::shared_ptr<IEntitySnapshot>& pSnapshot,
		IEntityCreationBatch& creationBatch);

	virtual void Initialize() override;
	virtual void PostInitialize() override;
	virtual void RegisterWithExternalSystems() override;
	virtual void UnregisterFromExternalSystems() override;

	virtual void ModifySerializedValues(
		SCEvt_ResourceContainerModifySerializedValueMapRequest&& request,
		CigMoveOnlyFunction<void(SCEvt_ResourceContainerModifySerializedValueMapResponse&&)>&& callback) override;
	virtual bool IsRegistered(TComponentPtr<IComponent> pComponent) const override;
	virtual void ReadSerializedResourceMap(const CigFunction<void(const TResourceValueMap&)>& fn) const override;
	virtual void ReadSerializedResourceValueState(const CigFunction<void(const SResourceValueState&)>& fn) const override;
	virtual void SubscribeToContentsModificationEvents(TComponentPtr<IComponent> pComponent) override;
	virtual void UnsubscribeFromContentsModificationEvents(TComponentPtr<IComponent> pComponent) override;

	void HandleComponentEvent(const SCEvt_OnAuthorityChanged& evt);
	void HandleComponentEvent(const SCEvt_ResourceContainerUnregister& evt);
	void HandleComponentEvent(const IEntityComponentResourceContainer::SCEvt_ResourceContainerModifySerializedValueMapForceRequest& evt);
	void HandleComponentEvent(const SCEvt_ResourceContainerModifySerializedValueMapRequest& evt);

	virtual SComponentEventHandlerFunction __RegisterEventHandler0__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_ResourceContainerModifySerializedValueMapRequest<const CEntityComponentResourceContainer&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_PostUpdate;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_ResourceContainerModifySerializedValueMapRequest::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_ResourceContainerModifySerializedValueMapRequest";
		EAuthorityPolicy authorityPolicy = EAuthorityPolicy::AuthorityOnly;
		handlerFunction.Apply(authorityPolicy);
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler1__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_ResourceContainerModifySerializedValueMapForceRequest<const CEntityComponentResourceContainer&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_PostUpdate;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = IEntityComponentResourceContainer::SCEvt_ResourceContainerModifySerializedValueMapForceRequest::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_ResourceContainerModifySerializedValueMapForceRequest";
		EAuthorityPolicy authorityPolicy = EAuthorityPolicy::AuthorityOnly;
		handlerFunction.Apply(authorityPolicy);
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler2__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_ResourceContainerUnregister<const CEntityComponentResourceContainer&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_PostUpdate;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_ResourceContainerUnregister::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_ResourceContainerUnregister";
		EAuthorityPolicy authorityPolicy = EAuthorityPolicy::AuthorityOnly;
		handlerFunction.Apply(authorityPolicy);
		return handlerFunction;
	}

	virtual SComponentEventHandlerFunction __RegisterEventHandler3__() const override
	{
		SComponentEventHandlerFunction handlerFunction;
		handlerFunction.eViewRatio = ECUSViewRatio::ECUS;
		handlerFunction.eAuthority = 0;
		handlerFunction.pThunk = &CreateEventHandlerThunkSCEvt_OnAuthorityChanged<const CEntityComponentResourceContainer&>::Invoke;
		handlerFunction.nEnvironment = EComponentExecutionEnvironment::All;
		handlerFunction.nPass = EComponentUpdate_PostNetworkStartUpdate;
		handlerFunction.nPolicy = EComponentEventHandlerPolicy::ALWAYS;
		handlerFunction.nEventId = SCEvt_OnAuthorityChanged::GetEventUniqueID();
		handlerFunction.sEventType = "SCEvt_OnAuthorityChanged";
		return handlerFunction;
	}

	virtual int64 GetCapacity() const override;
	virtual int64 GetOccupancy() const override;
	virtual EResourceContainerState GetState() const override;
	virtual void RemoveDisallowedResources(VectorMap<CryGUID, float>& composition) const override;
	virtual bool IsResourceAllowed(const CryGUID& resourceId) const override;
	virtual EResourceContainerMutabilityLevel GetMutabilityLevel() const override;

private:
	struct SLockableData
	{
		SLockableData()
			: m_currentState(SResourceContainerState::ToUnderlyingType(EResourceContainerState::None))
			, m_dirtyFreeFormValue(false)
			, m_lockRequestInFlight(false)
		{
		}

		CSerializedVariable<SResourceCrcState> m_serializedCrcMap;
		SResourceValueState m_resourceValueMap;
		CSerializedVariable<std::vector<SEntityIdComponentIdPair>> m_pendingRegisteredComponents;
		CSerializedVariable<std::vector<SEntityIdComponentIdPair>> m_registeredComponents;
		CSerializedVariable<std::vector<SEntityIdComponentIdPair>> m_listeningComponents;
		std::shared_ptr<IDistributedLockManager::CLockSession> m_sessionLock;
		IEntityPtr m_parentEntityPtr;
		CSerializedVariable<uint32> m_currentState;
		bool m_dirtyFreeFormValue;
		bool m_lockRequestInFlight;
	};

	struct SSharedLockableValue
	{
		template <typename TFunc>
		void WithValue(TFunc fn)
		{
			CryAutoLock<CIGCriticalSection> lock(m_criticalSection);
			fn(data);
		}

		template <typename TFunc>
		void WithConstValue(TFunc fn) const
		{
			CryAutoLock<CIGCriticalSection> lock(m_criticalSection);
			fn(data);
		}

	private:
		SLockableData data;
		mutable CIGCriticalSection m_criticalSection;
	};

	virtual void SetState(const EResourceContainerState state) override;

	bool ValidateEvent(
		const SCEvt_ResourceContainerModifySerializedValueMapRequest& evt,
		bool bIgnoreRegistration,
		const char* eventStr) const;

	EResourceContainerResult ModifySerializedValueMap_impl(
		const SCEvt_ResourceContainerModifySerializedValueMapRequest& evt,
		bool bIgnoreRegistration);

	void UpdateValueMapFromCrcState();
	void UpdateCrcMapFromResourceState();

	void DebugDraw() const;
	void DebugDrawLabel() const;
	void DebugDrawBox() const;
	bool FilterOutByDist(double dist) const;
	bool FilterOutByName(const char* name) const;
	void DebugDrawAsTarget();
	bool CheckIfTarget() const;
	CryStackStringT<char, 512> GetDebugDrawData() const;
	void SvRequestSetValueMap(const TResourceValueMap& valueMap);
	CryStackStringT<char, 512> GetDebugDumpData() const;

	CSerializedRemoteMethod<void(const TResourceValueMap&)> m_rmSvDebugSetValueMap;
	SSharedLockableValue m_lockableValue;
};
