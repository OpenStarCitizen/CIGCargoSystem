#pragma once

#include <CryCore/Containers/CigFunction.h>
#include <CryCore/Containers/CigTmpMap.h>
#include <CryCore/Containers/CigTmpVector.h>
#include <CryCore/CryString.h>
#include <CryCore/Events/EventBase.h>
#include <CryCore/Events/ILegacyEventSystem.h>
#include <CryCore/FixedString.h>
#include <CryEntitySystem/IComponent.h>
#include <CryEntitySystem/IEntity.h>
#include <ICIGCargoSystem/ResourceContainerUtilities.h>
#include <Inventory/InventoryId.h>
#include <atomic>
#include <map>
#include <vector>

inline constexpr uint64 kInvalidResourceContainerRequestId = 0;

struct SCEvt_ResourceContainerGetFreeFormValuesResponse
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x1Du);
		}
		return s_idx;
	}

	static EProfiledSubsystem s_eSubsystem;

	SEventCallstack* m_pCallstack = nullptr;
	uint64 requestId = kInvalidResourceContainerRequestId;
	EResourceContainerResult eResultCode = EResourceContainerResult::UNDEFINED;
	std::map<EntityId, TResourceValueMap> values;
};

struct SCEvt_ResourceContainerGetResourceValueMapsResponse
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x27u);
		}
		return s_idx;
	}

	static EProfiledSubsystem s_eSubsystem;

	SEventCallstack* m_pCallstack = nullptr;
	uint64 requestId = kInvalidResourceContainerRequestId;
	EResourceContainerResult eResultCode = EResourceContainerResult::UNDEFINED;
	std::map<EntityId, TResourceValueMap> values;
};

struct SResourceContainerModifyMapValuesRequest
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x32u);
		}
		return s_idx;
	}

	static EProfiledSubsystem s_eSubsystem;

	SEventCallstack* m_pCallstack = nullptr;
	EResourceContainerAction action = EResourceContainerAction::UNDEFINED;
	std::map<SInventoryId, std::map<EntityId, TResourceValueMap>> values;
	TComponentPtr<IComponent> pRequestingComponent;
	CryStringT<char> context;
};

struct SCEvt_ResourceContainerModifyFreeFormValueResponse
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x60u);
		}
		return s_idx;
	}

	static EProfiledSubsystem s_eSubsystem;

	SEventCallstack* m_pCallstack = nullptr;
	uint64 requestId = kInvalidResourceContainerRequestId;
	EResourceContainerResult eResultCode = EResourceContainerResult::UNDEFINED;
};

struct SCEvt_ResourceContainerModifySerializedValueMapRequest
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x6Au);
		}
		return s_idx;
	}

	static EProfiledSubsystem s_eSubsystem;

	SEventCallstack* m_pCallstack = nullptr;
	EResourceContainerAction action = EResourceContainerAction::UNDEFINED;
	TResourceValueMap valueMap;
	TComponentPtr<IComponent> pRegisteredComponent;
	CryStringT<char> context;
	bool bAssertOnBoundaryConditions = true;
	uint64 requestId = kInvalidResourceContainerRequestId;
	bool bDebugEvent = false;
};

struct SCEvt_ResourceContainerModifySerializedValueMapResponse
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x80u);
		}
		return s_idx;
	}

	static EProfiledSubsystem s_eSubsystem;

	SEventCallstack* m_pCallstack = nullptr;
	uint64 requestId = kInvalidResourceContainerRequestId;
	EResourceContainerResult eResultCode = EResourceContainerResult::UNDEFINED;
};

struct SCEvt_ResourceContainerUnregister
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x89u);
		}
		return s_idx;
	}

	static EProfiledSubsystem s_eSubsystem;

	SEventCallstack* m_pCallstack = nullptr;
	TComponentPtr<IComponent> pRegisteredComponent;
	CryStringT<char> context;
};

struct SCEvt_ResourceContainerContentsModified
{
	static EventID GetEventUniqueID()
	{
		static EventID s_idx = UNINITIALIZED_EVENT_ID;
		if (s_idx == UNINITIALIZED_EVENT_ID)
		{
			s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x9Bu);
		}
		return s_idx;
	}

	static EProfiledSubsystem s_eSubsystem;

	explicit SCEvt_ResourceContainerContentsModified(bool fromFreeFormUpdate)
		: m_pCallstack(nullptr)
		, bFromFreeform(fromFreeFormUpdate)
		, containerEntityId(INVALID_ENTITYID)
		, pRegisteredComponentThatCausedModificaton(nullptr)
	{
	}

	SEventCallstack* m_pCallstack;
	bool bFromFreeform;
	EntityId containerEntityId;
	TComponentPtr<IComponent> pRegisteredComponentThatCausedModificaton;
};

struct SResourceContainerBatchInitializeRequest
{
	struct SResourceInit
	{
		std::vector<EntityId> resourceContainerIds;
		TResourceValueMap valueMap;
	};

	std::vector<SResourceInit> resourceInits;
	CigMoveOnlyFunction<void(uint64, EResourceContainerResult)> callback;
	const char* context = nullptr;
};

class IEntityComponentResourceContainer : public IComponent
{
public:
	using TResourceClassEntityMap = std::map<CryGUID, std::vector<EntityId>, std::less<CryGUID>, TempAllocator<std::pair<const CryGUID, std::vector<EntityId>>>>;
	using TInventoryResourceClassEntityMap = std::map<SInventoryId, TResourceClassEntityMap, std::less<SInventoryId>, TempAllocator<std::pair<const SInventoryId, TResourceClassEntityMap>>>;

	struct SGlobalState
	{
		SGlobalState();

		std::atomic<uint64> currentOperationId;
	};

	struct SResourcePromisePayload
	{
		EResourceContainerResult eResultCode = EResourceContainerResult::UNDEFINED;
		std::map<EntityId, TResourceValueMap> values;
	};

	struct SCEvt_ResourceContainerModifySerializedValueMapForceRequest
	{
		static EventID GetEventUniqueID()
		{
			static EventID s_idx = UNINITIALIZED_EVENT_ID;
			if (s_idx == UNINITIALIZED_EVENT_ID)
			{
				s_idx = InitializeUniqueEventID(&s_idx, "C:\\workspace\\CryEngine\\Code\\CryEngine\\CryCommon\\ICIGCargoSystem/IEntityComponentResourceContainer.h", 0x136u);
			}
			return s_idx;
		}

		static EProfiledSubsystem s_eSubsystem;

		SEventCallstack* m_pCallstack = nullptr;
		SCEvt_ResourceContainerModifySerializedValueMapRequest requestEvt;
	};

	struct SValueCrcPair
	{
		TResourceValueMap values;
		uint32 entityClassCrc = 0;
	};

	IEntityComponentResourceContainer() = default;
	virtual ~IEntityComponentResourceContainer() override = default;

	static CIGInplaceTrie<EComponentTypeIndex>::SEntry GetUniqueComponentId()
	{
		static CIGInplaceTrie<EComponentTypeIndex>::SEntry s_componentTypeIndex = gEnv->pEntityComponentSystem->GetComponentId("IEntityComponentResourceContainer");
		return s_componentTypeIndex;
	}

	static CIGInplaceTrie<EComponentTypeIndex>::SEntry GetClassComponentId()
	{
		static CIGInplaceTrie<EComponentTypeIndex>::SEntry s_componentTypeIndex = gEnv->pEntityComponentSystem->GetComponentId("EntityComponentResourceContainer");
		return s_componentTypeIndex;
	}

	static const char* GetComponentClassName()
	{
		return "IEntityComponentResourceContainer";
	}

	static void GetCompatibleComponentNames(std::vector<const char*, TempAllocator<const char*>>& names)
	{
		names.push_back(GetComponentClassName());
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
		return IComponent::IsCompatible(componentId);
	}

	virtual EStringHandle GetProfileMarker_RWES() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("RegisterWithExternalSystems (%s)", "IEntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_UFES() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("UnregisterFromExternalSystems (%s)", "IEntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EProfiledSubsystem GetSubSystem() const override
	{
		return PROFILE_ENTITY;
	}

	virtual EStringHandle GetProfileMarker_Unregister() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("Unregister (%s)", "IEntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_DONE() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("DONE (%s)", "IEntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_Initialize() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("Initialize (%s)", "IEntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_PostInitialize() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("PostInitialize (%s)", "IEntityComponentResourceContainer");
		return s_profileMarker;
	}

	virtual EStringHandle GetProfileMarker_SpawnBatchComplete() const override
	{
		static EStringHandle s_profileMarker = gEnv->pCigProfile->FetchScopeHandle("SpawnBatchComplete (%s)", "IEntityComponentResourceContainer");
		return s_profileMarker;
	}

	static uint64 AsyncGetResourceValueMaps_WithCallback(
		const SInventoryId inventory,
		const TResourceClassEntityMap& resourceValueMapsRequests,
		CigMoveOnlyFunction<void(SCEvt_ResourceContainerGetResourceValueMapsResponse&&)>&& callback);

	static uint64 AsyncGetResourceValueMaps(
		const TInventoryResourceClassEntityMap& resourceValueMapsRequests,
		TComponentPtr<IComponent> pRequestingComponent);

	static uint64 AsyncGetResourceValueMaps(
		const SInventoryId inventory,
		const TResourceClassEntityMap& resourceValueMapsRequests,
		TComponentPtr<IComponent> pRequestingComponent);

	static uint64 AsyncModifySnapshotValues(SResourceContainerModifyMapValuesRequest&& request);
	static uint64 AsyncModifySnapshotValues(
		SResourceContainerModifyMapValuesRequest&& request,
		CigMoveOnlyFunction<void(SCEvt_ResourceContainerModifyFreeFormValueResponse&&)>&& callback);

	static uint64 AsyncModifyValueMaps(SResourceContainerModifyMapValuesRequest&& request);
	static uint64 AsyncModifyValueMaps(
		SResourceContainerModifyMapValuesRequest&& request,
		CigMoveOnlyFunction<void(SCEvt_ResourceContainerModifyFreeFormValueResponse&&)>&& callback);

	virtual void ModifySerializedValues(
		SCEvt_ResourceContainerModifySerializedValueMapRequest&& request,
		CigMoveOnlyFunction<void(SCEvt_ResourceContainerModifySerializedValueMapResponse&&)>&& callback) = 0;
	virtual bool IsRegistered(TComponentPtr<IComponent> pComponent) const = 0;
	virtual void ReadSerializedResourceMap(const CigFunction<void(const TResourceValueMap&)>& fn) const = 0;
	virtual void ReadSerializedResourceValueState(const CigFunction<void(const SResourceValueState&)>& fn) const = 0;
	virtual uint64 AsyncModifySerializedResourceMap(SCEvt_ResourceContainerModifySerializedValueMapRequest&& request);
	virtual void SubscribeToContentsModificationEvents(TComponentPtr<IComponent> pComponent) = 0;
	virtual void UnsubscribeFromContentsModificationEvents(TComponentPtr<IComponent> pComponent) = 0;
	virtual int64 GetCapacity() const = 0;
	virtual int64 GetOccupancy() const = 0;
	virtual EResourceContainerState GetState() const = 0;
	virtual void RemoveDisallowedResources(VectorMap<CryGUID, float>& composition) const = 0;
	virtual bool IsResourceAllowed(const CryGUID& resourceId) const = 0;
	virtual EResourceContainerMutabilityLevel GetMutabilityLevel() const = 0;
	virtual void DebugSendRemoteValueMap(TResourceValueMap& valueMap) const = 0;

	ILegacyEventSystem m_legacyEventSystem;

protected:
	static uint64 AsyncGetResourceValueMaps_Impl(
		const TInventoryResourceClassEntityMap& resourceValueMapsRequests,
		TComponentPtr<IComponent> pRequestingComponent,
		CigMoveOnlyFunction<void(SCEvt_ResourceContainerGetResourceValueMapsResponse&&)>&& callback);

	static const char* const kResourceContainerEntityIdNameFormat;
	static const char* const kResourceContainerCommonHolderName;

	static uint64 IncrementRequestId();
	static CryStackStringT<char, 512> GetEntityKeyName(EntityId entityId);
	static CryStackStringT<char, 512> GetEntityHolderName(EntityId entityId);
	static CryStackStringT<char, 512> GetUniqueHolderName(EntityId entityId);
	static CryStackStringT<char, 512> GetCommonHolderName();

private:
	virtual void SetState(const EResourceContainerState state) = 0;
};
