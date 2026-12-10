#include "pch.h"
#include "Core/EntityComponentResourceContainer.h"

#include <CryCore/Assert/CryAssert.h>
#include <CryCore/Containers/StlUtils.h>
#include <CryCore/Math/Cry_Geo.h>
#include <CryCore/Profiling/CigProfile.h>
#include <CryCore/Tracing/CigTrace.h>
#include <CryDataCore/DataCoreRecordRef.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/IEntityClass.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CryEntitySystem/ISerializedComponent.h>
#include <CryGame/IGame.h>
#include <CryGame/IPlayer.h>
#include <CryRenderer/IRenderAuxGeom.h>
#include <CryRenderer/IRenderer.h>
#include <CrySystem/IConsole.h>
#include <CryZoneSystem/IZoneSystem.h>
#include <Crafting/MaterialQualityGeneration.h>
#include <EASTL/vector.h>
#include <IGameDll/IInteractorComponent.h>
#include <cfloat>
#include <cstdlib>

static const char* RESOURCE_CONTAINER_SET_RESOURCE = "g_resourceContainer.SetResource";
static const char* RESOURCE_CONTAINER_SET_RESOURCE_HELPSTRING = "Sets resource value for highlighted resource containers. Usage: g_resourceContainer.SetResource <record name> <SCU>";
static const char* RESOURCE_CONTAINER_DEBUG_HELPSTRING = "Sets resource value for highlighted resource containers. Usage: g_resourceContainer.SetResource <record name> <SCU>";

int32 i_debug_resource_container = 1;

struct EntityComponentResourceContainerAutoRegComponent : public SAutoRegisterDataCoreComponent
{
	virtual void RegisterComponent() override
	{
		static SComponentCreator<CEntityComponentResourceContainer> _creator(32);
		IComponent::RegisterComponentFactory(&_creator);
	}

	virtual void RegisterFlownode() override
	{
	}

	virtual void RegisterParams() override
	{
		const bool bDoPostLoad = ShouldPostLoad();
		RegisterDataCoreStructure<SResourceContainerParams>(bDoPostLoad);
	}
};

static EntityComponentResourceContainerAutoRegComponent g__EntityComponentResourceContainerAutoRegComponent;

void CEntityComponentResourceContainer::RegisterCVars()
{
	REGISTER_COMMAND(
		RESOURCE_CONTAINER_SET_RESOURCE,
		CEntityComponentResourceContainer::DebugSetResourceForHighlighted,
		VF_DEV_ONLY,
		RESOURCE_CONTAINER_SET_RESOURCE_HELPSTRING);

	gEnv->pConsole->RegisterAutoComplete(
		RESOURCE_CONTAINER_SET_RESOURCE,
		ResourceContainerUtilities::GetResourceTypesAutoComplete());

	REGISTER_CVAR2(
		"i_debug_resource_container",
		&i_debug_resource_container,
		1,
		VF_DEV_ONLY | VF_NET_SYNCED,
		RESOURCE_CONTAINER_DEBUG_HELPSTRING);
}

CEntityComponentResourceContainer::CEntityComponentResourceContainer()
	: m_rmSvDebugSetValueMap(this, &CEntityComponentResourceContainer::SvRequestSetValueMap)
{
}

CEntityComponentResourceContainer::~CEntityComponentResourceContainer()
{
}

void CEntityComponentResourceContainer::PrepareEntityCreation(
	const SEntityCreationParams& creationParams,
	std::shared_ptr<IEntitySnapshot>& pSnapshot,
	IEntityCreationBatch& creationBatch)
{
	const SResourceContainerParams* pParams = creationParams.GetComponentParams<SResourceContainerParams>(GetClassComponentId());
	if (pParams != nullptr
		&& pParams->GetMutabilityLevel() != EResourceContainerMutabilityLevel::Static
		&& pParams->generateRandomQuality)
	{
		if (!pSnapshot->Has(RC_SERIALIZED_MAP_NAME))
		{
			eastl::vector<uint32> locationIds = Crafting::GetLocationIdsForQualityDetermination(creationParams, creationBatch);
			SResourceValueState initialState;
			SResourceContainerInitArgs initArgs(
				pParams,
				creationParams.GetId(),
				eastl::span<const uint32>(locationIds),
				true);
			initialState.AdjustValueMap(initArgs);
			initialState.IncrementVersion();
			pSnapshot->Set(RC_SERIALIZED_MAP_NAME, ResourceContainerUtilities::CrcStateFromResourceState(initialState));
		}
	}
}

void CEntityComponentResourceContainer::Initialize()
{
	m_lockableValue.WithValue([this](SLockableData& data)
	{
		data.m_parentEntityPtr = GetEntityPtr();
	});
}

void CEntityComponentResourceContainer::PostInitialize()
{
	TComponentPtr<ISerializedComponent> pSC = QueryComponent<ISerializedComponent>();
	m_lockableValue.WithValue([this, pSC](SLockableData& data)
	{
		const char* RC_SERIALIZED_COMPONENTS_NAME = "rsrccntr.cmps";
		const char* RC_SERIALIZED_LISTENER_COMPONENTS_NAME = "rsrccntr.lstncmps";
		const char* RC_SERIALIZED_CURRENT_STATE = "rsrccntr.currstate";

		pSC->RegisterVariable(
			data.m_serializedCrcMap,
			RC_SERIALIZED_MAP_NAME,
			m_componentID,
			nullptr,
			[this]()
			{
				UpdateValueMapFromCrcState();
			});

		pSC->RegisterVariable(
			data.m_registeredComponents,
			SSerializedVariableParams(CryStringT<char>(RC_SERIALIZED_COMPONENTS_NAME), m_componentID, eSVF_Type_Persistence),
			nullptr,
			CigFunction<void()>());

		pSC->RegisterVariable(
			data.m_listeningComponents,
			SSerializedVariableParams(CryStringT<char>(RC_SERIALIZED_LISTENER_COMPONENTS_NAME), m_componentID, eSVF_Type_Persistence),
			nullptr,
			CigFunction<void()>());

		pSC->RegisterVariable(
			data.m_currentState,
			SSerializedVariableParams(CryStringT<char>(RC_SERIALIZED_CURRENT_STATE), m_componentID, eSVF_Type_Persistence),
			nullptr,
			CigFunction<void()>());

		pSC->RegisterRemoteMethod(
			m_rmSvDebugSetValueMap,
			SSerializedRemoteMethodParams(
				CryStringT<char>("SvDebugSetValueMap"),
				m_componentID,
				ESerializedRemoteMethodDirection::Authority,
				ESerializedRemoteMethodLocal::IfAuthorityLocal),
			nullptr);
	});
}

void CEntityComponentResourceContainer::RegisterWithExternalSystems()
{
}

void CEntityComponentResourceContainer::UnregisterFromExternalSystems()
{
}

uint64 CEntityComponentResourceContainer::GetEventSubscriptions() const
{
	return ENTITY_EVENT_BIT(ENTITY_EVENT_RESET);
}

void CEntityComponentResourceContainer::ProcessEvent(SEntityEvent& event)
{
}

void CEntityComponentResourceContainer::HandleComponentEvent(const SCEvt_ResourceContainerUnregister& evt)
{
}

void CEntityComponentResourceContainer::HandleComponentEvent(const SCEvt_OnAuthorityChanged& evt)
{
}

void CEntityComponentResourceContainer::DebugUpdate(Vec2& rScreenPos, const SEntityUpdateContext& rContext)
{
	if (ResourceContainerUtilities::SGlobalDebugVariables::g_drawMode == EResourceContainerDebugDrawMode::info)
	{
		DebugDrawBox();
		DebugDrawLabel();
	}

	if (ResourceContainerUtilities::SGlobalDebugVariables::g_drawMode == EResourceContainerDebugDrawMode::target && CheckIfTarget())
	{
		DebugDrawAsTarget();
	}
}

bool CEntityComponentResourceContainer::DebugIsHighlighted() const
{
	if (ResourceContainerUtilities::SGlobalDebugVariables::g_drawMode == EResourceContainerDebugDrawMode::target && CheckIfTarget())
	{
		return true;
	}

	if (ResourceContainerUtilities::SGlobalDebugVariables::g_drawMode != EResourceContainerDebugDrawMode::info)
	{
		return false;
	}

	if (FilterOutByDist(static_cast<double>(ResourceContainerUtilities::SGlobalDebugVariables::g_distFilter)))
	{
		return false;
	}

	return !FilterOutByName(ResourceContainerUtilities::SGlobalDebugVariables::g_nameFilter.c_str());
}

void CEntityComponentResourceContainer::ModifySerializedValues(
	SCEvt_ResourceContainerModifySerializedValueMapRequest&& request,
	CigMoveOnlyFunction<void(SCEvt_ResourceContainerModifySerializedValueMapResponse&&)>&& callback)
{
	SCEvt_ResourceContainerModifySerializedValueMapResponse response;
	response.m_pCallstack = nullptr;
	response.requestId = kInvalidResourceContainerRequestId;
	response.eResultCode = ModifySerializedValueMap_impl(request, true);
	callback(std::move(response));
}

void CEntityComponentResourceContainer::ReadSerializedResourceMap(const CigFunction<void(const TResourceValueMap&)>& fn) const
{
	CRY_ASSERT(!GetEntityPtr()->CheckFlags(ENTITY_FLAG_LOCAL_ONLY));

	const SResourceContainerParams& resourceContainerParams = Params();
	if (resourceContainerParams.GetMutabilityLevel() == EResourceContainerMutabilityLevel::Static)
	{
		TResourceValueMap rValueMap;
		if (resourceContainerParams.defaultComposition.empty())
		{
			if (g_resourceContainerDebug.verbosity >= 1)
			{
				CIG_TRACE_ERROR(
					{ ETraceTag::Resource },
					"[$$] Resource Container component for entity class [$$] in resourceContainerEntries is marked immutable but has no default composition!",
					"CEntityComponentResourceContainer::ReadSerializedResourceMap",
					GetEntityPtr()->GetClass()->GetName());
			}
		}
		else
		{
			rValueMap.GetContainer().reserve(resourceContainerParams.defaultComposition.size());
			SResourceContainerInitArgs initArgs(&resourceContainerParams, INVALID_ENTITYID, eastl::span<const uint32>(), false);
			ResourceContainerUtilities::GenerateValueMapFromDefaultComposition(initArgs, rValueMap);
		}
		fn(rValueMap);
		return;
	}

	m_lockableValue.WithConstValue([&fn, &resourceContainerParams](const SLockableData& data)
	{
		SResourceContainerInitArgs resourceContainerInitArgs(&resourceContainerParams, INVALID_ENTITYID, eastl::span<const uint32>(), false);
		TResourceValueMap adjustedMap = ResourceContainerUtilities::GetValueMapAdjusted(resourceContainerInitArgs, data.m_resourceValueMap);
		fn(adjustedMap);
	});
}

void CEntityComponentResourceContainer::ReadSerializedResourceValueState(const CigFunction<void(const SResourceValueState&)>& fn) const
{
	m_lockableValue.WithConstValue([&fn](const SLockableData& data)
	{
		fn(data.m_resourceValueMap);
	});
}

void CEntityComponentResourceContainer::SubscribeToContentsModificationEvents(TComponentPtr<IComponent> pComponent)
{
	TComponentPtr<IComponent> pc = pComponent;
	if (!pc)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"Requesting component not valid, container[$$], component[$$]",
				cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
				cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()));
		}
		return;
	}

	if (!GetEntityPtr()->IsAuthorityPossible()
		|| !GetEntityPtr()->HasAuthority()
		|| GetEntityPtr()->CheckFlags(ENTITY_FLAG_LOCAL_ONLY))
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"Invalid authority subscription request, container[$$], component[$$]",
				cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
				cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()));
		}
		return;
	}

	if (g_resourceContainerDebug.verbosity >= 2)
	{
		CIG_TRACE_INFO(
			{ ETraceTag::Resource },
			"[name:$$] [class:$$] [id:$$] [req component:$$]",
			cigTraceFld_text<cigTraceFldDef_Name>(GetEntityPtr()->GetName()),
			cigTraceFld_text<cigTraceFldDef_Name>(GetEntityPtr()->GetClass()->GetName()),
			cigTraceFld_entityId<cigTraceFldDef_EntityId>(GetEntityPtr().GetId()),
			cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()));
	}

	m_lockableValue.WithValue([&pc](SLockableData& data)
	{
		SEntityIdComponentIdPair newPair;
		newPair.entityId = pc->GetEntityPtr().GetId();
		newPair.componentIdHash = static_cast<uint64>(pc->GetComponentID().GetRaw());

		std::vector<SEntityIdComponentIdPair>& listeners = data.m_listeningComponents.Write();
		stl::push_back_unique_if(listeners, [&newPair](const SEntityIdComponentIdPair& p)
		{
			return p.entityId == newPair.entityId && p.componentIdHash == newPair.componentIdHash;
		}, newPair);
	});
}

void CEntityComponentResourceContainer::UnsubscribeFromContentsModificationEvents(TComponentPtr<IComponent> pComponent)
{
	TComponentPtr<IComponent> pc = pComponent;
	if (pc == nullptr)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"[$$] Trying to unregister a null component",
				cigTraceFld_text<cigTraceFldDef_Function>("CEntityComponentResourceContainer::UnsubscribeFromContentsModificationEvents"));
		}
		return;
	}

	if (!GetEntityPtr()->IsAuthorityPossible()
		|| !GetEntityPtr()->HasAuthority()
		|| GetEntityPtr()->CheckFlags(ENTITY_FLAG_LOCAL_ONLY))
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"Invalid authority unsubscription request, container[$$], component[$$]",
				cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
				cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()));
		}
		return;
	}

	if (g_resourceContainerDebug.verbosity >= 2)
	{
		CIG_TRACE_INFO(
			{ ETraceTag::Resource },
			"[name:$$] [class:$$] [id:$$] [req component:$$]",
			cigTraceFld_text<cigTraceFldDef_Name>(GetEntityPtr()->GetName()),
			cigTraceFld_text<cigTraceFldDef_Name>(GetEntityPtr()->GetClass()->GetName()),
			cigTraceFld_entityId<cigTraceFldDef_EntityId>(GetEntityPtr().GetId()),
			cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()));
	}

	m_lockableValue.WithValue([&pc](SLockableData& data)
	{
		SEntityIdComponentIdPair newPair;
		newPair.entityId = pc->GetEntityPtr().GetId();
		newPair.componentIdHash = static_cast<uint64>(pc->GetComponentID().GetRaw());

		std::vector<SEntityIdComponentIdPair>& listeners = data.m_listeningComponents.Write();
		stl::find_and_erase_if(listeners, [&newPair](const SEntityIdComponentIdPair& p)
		{
			return p.entityId == newPair.entityId && p.componentIdHash == newPair.componentIdHash;
		});
	});
}

bool CEntityComponentResourceContainer::ValidateEvent(
	const SCEvt_ResourceContainerModifySerializedValueMapRequest& evt,
	bool bIgnoreRegistration,
	const char* eventStr) const
{
	CRY_ASSERT(!GetEntityPtr()->CheckFlags(ENTITY_FLAG_LOCAL_ONLY));

	TComponentPtr<IComponent> pc = evt.pRegisteredComponent;
	if (pc == nullptr)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"Requesting component not valid, container[$$]",
				cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()));
		}
		return false;
	}

	if (evt.action == EResourceContainerAction::UNDEFINED)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"[$$] \t\t\tInvalid action, component[$$] container[$$] action[$$]",
				cigTraceFld_text<cigTraceFldDef_Name>(eventStr),
				cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()),
				cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
				cigTraceFld_text<cigTraceFldDef_Name>(SResourceContainerAction::FromEnum(evt.action)));
		}
		return false;
	}

	if (!bIgnoreRegistration && !IsRegistered(pc) && !evt.bDebugEvent)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"[$$] \t\t\tRequesting component not registered, component[$$] container[$$]",
				cigTraceFld_text<cigTraceFldDef_Name>(eventStr),
				cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()),
				cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()));
		}
		return false;
	}

	if (!ResourceContainerUtilities::AreResourcesAllowed(Params(), evt.valueMap))
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CryStackStringT<char, 512> debugDump = ResourceContainerUtilities::GetDebugDumpValueMap(evt.valueMap);
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"[$$]Requesting resource no allowed, container[$$]\request:[$$]\n",
				cigTraceFld_text<cigTraceFldDef_Name>(eventStr),
				cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
				cigTraceFld_text<cigTraceFldDef_Name>(debugDump.c_str()));
		}
		return false;
	}

	return true;
}

void CEntityComponentResourceContainer::HandleComponentEvent(const SCEvt_ResourceContainerModifySerializedValueMapRequest& evt)
{
	ModifySerializedValueMap_impl(evt, false);
}

void CEntityComponentResourceContainer::HandleComponentEvent(const IEntityComponentResourceContainer::SCEvt_ResourceContainerModifySerializedValueMapForceRequest& evt)
{
	ModifySerializedValueMap_impl(evt.requestEvt, true);
}

EResourceContainerResult CEntityComponentResourceContainer::ModifySerializedValueMap_impl(
	const SCEvt_ResourceContainerModifySerializedValueMapRequest& evt,
	bool bIgnoreRegistration)
{
	CRY_ASSERT(!GetEntityPtr()->CheckFlags(ENTITY_FLAG_LOCAL_ONLY));
	CIG_PROFILE_FUNCTION(PROFILE_GAME_ITEM_RESOURCE);

	SCEvt_ResourceContainerModifySerializedValueMapResponse responseEvt;
	responseEvt.requestId = evt.requestId;
	responseEvt.eResultCode = EResourceContainerResult::Error_InvalidRequest;

	if (!ResourceContainerUtilities::CheckAuthority(GetEntityPtr(), "CEntityComponentResourceContainer::ModifySerializedValueMap_impl"))
	{
		if (evt.pRegisteredComponent)
		{
			gEnv->pEntitySystem->QueueEventToComponent(evt.pRegisteredComponent.get(), responseEvt);
		}
		return responseEvt.eResultCode;
	}

	if (!ValidateEvent(evt, bIgnoreRegistration, "Event : SCEvt_ResourceContainerSetSerializedValueMap"))
	{
		if (evt.pRegisteredComponent)
		{
			gEnv->pEntitySystem->QueueEventToComponent(evt.pRegisteredComponent.get(), responseEvt);
		}
		return responseEvt.eResultCode;
	}

	TComponentPtr<IComponent> pc = evt.pRegisteredComponent;
	if (g_resourceContainerDebug.verbosity >= 2)
	{
		CryStackStringT<char, 512> debugDump = ResourceContainerUtilities::GetDebugDumpValueMap(evt.valueMap);
		CIG_TRACE_INFO(
			{ ETraceTag::Resource },
			"[$$] \t\t[name:$$] [class:$$] [id:$$] [req component:$$] [context:$$] [action:$$]\n \t\t[values]:\n$$",
			cigTraceFld_text<cigTraceFldDef_Name>("Event : SCEvt_ResourceContainerSetSerializedValueMap"),
			cigTraceFld_text<cigTraceFldDef_Name>(GetEntityPtr()->GetName()),
			cigTraceFld_text<cigTraceFldDef_Name>(GetEntityPtr()->GetClass()->GetName()),
			cigTraceFld_entityId<cigTraceFldDef_EntityId>(GetEntityPtr().GetId()),
			cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()),
			cigTraceFld_text<cigTraceFldDef_Name>(evt.context.c_str()),
			cigTraceFld_text<cigTraceFldDef_Name>(SResourceContainerAction::FromEnum(evt.action)),
			cigTraceFld_text<cigTraceFldDef_Name>(debugDump.c_str()));
	}

	m_lockableValue.WithValue([this, &evt, bIgnoreRegistration, &responseEvt](SLockableData& data)
	{
		bool locked = bIgnoreRegistration
			|| data.m_lockRequestInFlight
			|| data.m_sessionLock != nullptr
			|| SResourceContainerState::FromType(data.m_currentState.Read()) == EResourceContainerState::LocalOnlySerializedVariableAccess
			|| evt.bDebugEvent;

		locked = true;
		if (!locked)
		{
			if (g_resourceContainerDebug.verbosity >= 1)
			{
				CIG_TRACE_ERROR(
					{ ETraceTag::Resource },
					"Trying to use serialized data with invalid lock! Entity[$$] Class[$$]",
					cigTraceFld_text<cigTraceFldDef_Name>(data.m_parentEntityPtr ? data.m_parentEntityPtr->GetName() : "(unknown)"),
					cigTraceFld_text<cigTraceFldDef_Name>(data.m_parentEntityPtr ? data.m_parentEntityPtr->GetClass()->GetName() : "(unknown)"));
			}
		}

		TResourceValueMap requestMap = evt.valueMap;
		if (!data.m_resourceValueMap.IsInitialized())
		{
			SResourceContainerInitArgs resourceContainerInitArgs(&Params(), INVALID_ENTITYID, eastl::span<const uint32>(), false);
			data.m_resourceValueMap.AdjustValueMap(resourceContainerInitArgs);
		}

		TResourceValueTmpMap tmpMap = ResourceContainerUtilities::MapAfterRequest(data.m_resourceValueMap.ReadMap(), requestMap, evt.action);
		const int64 checkCapacity = Params().capacity->ConvertToResourceValue();
		const int64 requestOccupancy = ResourceContainerUtilities::GetValueMapOccupancy(tmpMap);

		if (checkCapacity < requestOccupancy)
		{
			if (evt.bAssertOnBoundaryConditions)
			{
				if (g_resourceContainerDebug.verbosity >= 1)
				{
					CryStackStringT<char, 512> debugDump = ResourceContainerUtilities::GetDebugDumpValueMap(evt.valueMap);
					CIG_TRACE_ERROR(
						{ ETraceTag::Resource },
						"[$$]Requesting resources overflow, container[$$], context[$$]\n request[$$]\n",
						cigTraceFld_text<cigTraceFldDef_Name>("Event : SCEvt_ResourceContainerSetSerializedValueMap"),
						cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
						cigTraceFld_text<cigTraceFldDef_Name>(evt.context.c_str()),
						cigTraceFld_text<cigTraceFldDef_Name>(debugDump.c_str()));
				}
			}
			else if (g_resourceContainerDebug.verbosity >= 2)
			{
				CryStackStringT<char, 512> debugDump = ResourceContainerUtilities::GetDebugDumpValueMap(evt.valueMap);
				CIG_TRACE_INFO(
					{ ETraceTag::Resource },
					"[$$]Requesting resources overflow, container[$$], context[$$]\n request[$$]\n",
					cigTraceFld_text<cigTraceFldDef_Name>("Event : SCEvt_ResourceContainerSetSerializedValueMap"),
					cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
					cigTraceFld_text<cigTraceFldDef_Name>(evt.context.c_str()),
					cigTraceFld_text<cigTraceFldDef_Name>(debugDump.c_str()));
			}

			responseEvt.eResultCode = EResourceContainerResult::Error_CapacityOverflow;
			gEnv->pEntitySystem->QueueEventToComponent(evt.pRegisteredComponent.get(), responseEvt);
			return;
		}

		if (!ResourceContainerUtilities::AllValuesPositive(tmpMap))
		{
			if (evt.bAssertOnBoundaryConditions)
			{
				if (g_resourceContainerDebug.verbosity >= 1)
				{
					CryStackStringT<char, 512> debugDump = ResourceContainerUtilities::GetDebugDumpValueMap(evt.valueMap);
					CIG_TRACE_ERROR(
						{ ETraceTag::Resource },
						"[$$]Requesting resources result negative, container[$$], context[$$]\n request[$$]\n",
						cigTraceFld_text<cigTraceFldDef_Name>("Event : SCEvt_ResourceContainerSetSerializedValueMap"),
						cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
						cigTraceFld_text<cigTraceFldDef_Name>(evt.context.c_str()),
						cigTraceFld_text<cigTraceFldDef_Name>(debugDump.c_str()));
				}
			}
			else if (g_resourceContainerDebug.verbosity >= 2)
			{
				CryStackStringT<char, 512> debugDump = ResourceContainerUtilities::GetDebugDumpValueMap(evt.valueMap);
				CIG_TRACE_INFO(
					{ ETraceTag::Resource },
					"[$$]Requesting resources result negative, container[$$], context[$$]\n request[$$]\n",
					cigTraceFld_text<cigTraceFldDef_Name>("Event : SCEvt_ResourceContainerSetSerializedValueMap"),
					cigTraceFld_text<cigTraceFldDef_Name>(GetEntity()->GetName()),
					cigTraceFld_text<cigTraceFldDef_Name>(evt.context.c_str()),
					cigTraceFld_text<cigTraceFldDef_Name>(debugDump.c_str()));
			}

			responseEvt.eResultCode = EResourceContainerResult::Error_OccupancyNegative;
			gEnv->pEntitySystem->QueueEventToComponent(evt.pRegisteredComponent.get(), responseEvt);
			return;
		}

		SResourceValueState& state = data.m_resourceValueMap;
		data.m_dirtyFreeFormValue = true;
		ResourceContainerUtilities::ModifyValueStateByAction(state, evt.valueMap, evt.action);
		state.IncrementVersion();
		UpdateCrcMapFromResourceState();

		responseEvt.eResultCode = EResourceContainerResult::Success;
		gEnv->pEntitySystem->QueueEventToComponent(evt.pRegisteredComponent.get(), responseEvt);

		const EntityId entityId = GetEntityPtr().GetId();
		SCEvt_ResourceContainerContentsModified notifyEvt(false);
		notifyEvt.containerEntityId = entityId;
		notifyEvt.pRegisteredComponentThatCausedModificaton = evt.pRegisteredComponent;

		gEnv->pEntitySystem->QueueEventToEntity(GetEntityPtr(), notifyEvt);
		m_legacyEventSystem.DispatchNotifyEvent(notifyEvt);

		const std::vector<SEntityIdComponentIdPair>& listeningComponents = data.m_listeningComponents.Read();
		for (const SEntityIdComponentIdPair& pair : listeningComponents)
		{
			if (pair.entityId != entityId)
			{
				IEntityPtr pOtherEntity = gEnv->pEntitySystem->GetEntityPtr(pair.entityId);
				if (pOtherEntity)
				{
					gEnv->pEntitySystem->QueueEventToEntity(pOtherEntity, notifyEvt);
				}
			}
		}
	});

	return responseEvt.eResultCode;
}

void CEntityComponentResourceContainer::UpdateCrcMapFromResourceState()
{
	if (GetEntity()->HasAuthority())
	{
		m_lockableValue.WithValue([this](SLockableData& data)
		{
			data.m_serializedCrcMap.Write() = ResourceContainerUtilities::CrcStateFromResourceState(data.m_resourceValueMap);
		});
	}
}

void CEntityComponentResourceContainer::UpdateValueMapFromCrcState()
{
	m_lockableValue.WithValue([this](SLockableData& data)
	{
		data.m_resourceValueMap = ResourceContainerUtilities::ValueStateFromCrcState(data.m_serializedCrcMap.Read());
	});
}

int64 CEntityComponentResourceContainer::GetCapacity() const
{
	CRY_ASSERT(Params().capacity);
	return Params().capacity->ConvertToMicroSCUs();
}

int64 CEntityComponentResourceContainer::GetOccupancy() const
{
	int64 occupancy = 0;
	ReadSerializedResourceMap([&occupancy](const TResourceValueMap& map)
	{
		occupancy = ResourceContainerUtilities::GetValueMapOccupancy(map);
	});
	return occupancy;
}

EResourceContainerState CEntityComponentResourceContainer::GetState() const
{
	EResourceContainerState state = EResourceContainerState::None;
	m_lockableValue.WithConstValue([&state](const SLockableData& data)
	{
		state = SResourceContainerState::FromType(data.m_currentState.Read());
	});
	return state;
}

void CEntityComponentResourceContainer::SetState(const EResourceContainerState state)
{
	CRY_ASSERT(SResourceContainerState::InRange(state));
	m_lockableValue.WithValue([&state](SLockableData& data)
	{
		data.m_currentState = SResourceContainerState::ToUnderlyingType(state);
	});
}

void CEntityComponentResourceContainer::RemoveDisallowedResources(VectorMap<CryGUID, float>& composition) const
{
	ResourceContainerUtilities::RemoveDisallowedResources(Params(), composition);
}

bool CEntityComponentResourceContainer::IsResourceAllowed(const CryGUID& resourceId) const
{
	std::vector<CryGUID, TempAllocator<CryGUID>> resources = { resourceId };
	return ResourceContainerUtilities::AreResourcesAllowed(Params(), resources);
}

EResourceContainerMutabilityLevel CEntityComponentResourceContainer::GetMutabilityLevel() const
{
	if (!HasParams())
	{
		return EResourceContainerMutabilityLevel::ReadWrite;
	}
	return Params().GetMutabilityLevel();
}

bool CEntityComponentResourceContainer::IsRegistered(TComponentPtr<IComponent> pComponent) const
{
	return pComponent != nullptr;
}

CryStackStringT<char, 512> CEntityComponentResourceContainer::GetDebugDrawData() const
{
	CryStackStringT<char, 512> s;
	m_lockableValue.WithConstValue([this, &s](const SLockableData& data)
	{
		s.append(GetEntity()->GetEntityTextDescription());
		s.append("\n");
		const EResourceContainerState currentState = SResourceContainerState::FromType(data.m_currentState.Read());
		s.append(SResourceContainerState::FromEnum(currentState));
		s.append("\n");
		s.append(ResourceContainerUtilities::GetDebugDumpValueMap(data.m_resourceValueMap.ReadMap()));
		if (data.m_resourceValueMap.IsInitialized())
		{
			s.append("Initialized");
		}
		else
		{
			s.append("Not Initialized");
		}
	});
	return s;
}

bool CEntityComponentResourceContainer::CheckIfTarget() const
{
	IPlayer* pClientPlayer = gEnv->pGame->GetClientPlayer();
	if (pClientPlayer == nullptr)
	{
		return false;
	}

	IInteractorComponent* pi = pClientPlayer->GetEntityPtr()->QueryComponent<IInteractorComponent>().get();
	if (pi == nullptr)
	{
		return false;
	}

	return GetEntityPtr().GetId() == pi->GetDebugId();
}

void CEntityComponentResourceContainer::DebugDrawLabel() const
{
	if (!ResourceContainerUtilities::CheckIsClient("CEntityComponentResourceContainer::DebugDrawLabel"))
	{
		return;
	}

	IRenderer* pRender = gEnv->pRenderer;
	pRender->GetIRenderAuxGeom();

	const Vec3d wp = GetEntity()->GetWorldTM(EEntityWorldTransform::WithinGroup).GetTranslation();
	if (wp != Vec3d(ZERO))
	{
		float colorsYellow[4] = { 1.0f, 1.0f, 0.0f, 1.0f };
		CryStackStringT<char, 512> labelInfo = GetDebugDrawData();
		pRender->DrawLabelEx(wp, 1.3f, colorsYellow, true, true, "%s", labelInfo.c_str());
	}
}

void CEntityComponentResourceContainer::DebugDrawBox() const
{
	if (!ResourceContainerUtilities::CheckIsClient("CEntityComponentResourceContainer::DebugDrawBox"))
	{
		return;
	}

	IRenderer* pRender = gEnv->pRenderer;
	IRenderAuxGeom* pRenderAux = pRender->GetIRenderAuxGeom();

	ColorB boundsColor(255, 255, 0, 255);
	AABB box(AABB::RESET);
	box = GetEntity()->GetLocalBounds(EEntityBounds::RENDERING);

	if (box.min == box.max)
	{
		const Vec3d wp = GetEntity()->GetWorldTM(EEntityWorldTransform::WithinGroup).GetTranslation();
		if (wp == Vec3d(ZERO))
		{
			return;
		}

		box.min = Vec3(wp) - Vec3(0.1f, 0.1f, 0.1f);
		box.max = Vec3(wp) + Vec3(0.1f, 0.1f, 0.1f);
	}

	pRenderAux->DrawAABB(
		AABBd(box),
		GetEntity()->GetWorldTM(EEntityWorldTransform::WithinGroup),
		false,
		boundsColor,
		eBBD_Extremes_Color_Encoded);
}

bool CEntityComponentResourceContainer::FilterOutByDist(double dist) const
{
	if (!ResourceContainerUtilities::CheckIsClient("CEntityComponentResourceContainer::FilterOutByDist"))
	{
		return true;
	}

	if (dist < static_cast<double>(FLT_EPSILON))
	{
		return false;
	}

	IPlayer* pClientPlayer = gEnv->pGame->GetClientPlayer();
	if (pClientPlayer == nullptr)
	{
		return true;
	}

	const Vec3d vPlayerWorldSpace = pClientPlayer->GetEntityPtr()->GetWorldTM(EEntityWorldTransform::WithinGroup).GetTranslation();
	const Vec3d vEntityWorldSpace = GetEntityPtr()->GetWorldTM(EEntityWorldTransform::WithinGroup).GetTranslation();
	const double diff = (vPlayerWorldSpace - vEntityWorldSpace).GetLengthSquared();
	return (dist * dist) < diff;
}

bool CEntityComponentResourceContainer::FilterOutByName(const char* name) const
{
	if (!ResourceContainerUtilities::CheckIsClient("CEntityComponentResourceContainer::FilterOutByName"))
	{
		return true;
	}

	CryStackStringT<char, 512> nameStr(Params().GetTypeName());
	return nameStr.find(name) == CryStackStringT<char, 512>::npos;
}

void CEntityComponentResourceContainer::DebugDrawAsTarget()
{
	DebugDrawBox();
	DebugDrawLabel();
}

void CEntityComponentResourceContainer::SvRequestSetValueMap(const TResourceValueMap& valueMap)
{
	SCEvt_ResourceContainerModifySerializedValueMapRequest evt;
	evt.action = EResourceContainerAction::Set;
	evt.pRegisteredComponent = GetComponentPtr();
	evt.valueMap = valueMap;
	evt.bDebugEvent = true;
	gEnv->pEntitySystem->QueueEventToComponent(this, evt);
}

void CEntityComponentResourceContainer::DebugSendRemoteValueMap(TResourceValueMap& valueMap) const
{
	m_rmSvDebugSetValueMap(valueMap);
}

void CEntityComponentResourceContainer::DebugSetResourceForHighlighted(IConsoleCmdArgs* pArgs)
{
	if (!ResourceContainerUtilities::CheckIsClient("CEntityComponentResourceContainer::DebugSetResourceForHighlighted"))
	{
		return;
	}

	CryStringT<char> filterString;
	if (pArgs->GetArgCount() != 3)
	{
		if (g_resourceContainerDebug.verbosity >= 2)
		{
			CIG_TRACE_INFO({ ETraceTag::Resource }, "[$$] invalid params. Check usage with ?", pArgs->GetArg(0));
		}
		return;
	}

	const char* resourceTypeName = pArgs->GetArg(1);
	DataCoreRecordRef<SResourceType> pRecord = gEnv->pDataCore->GetRecord<SResourceType>(ResourceContainerUtilities::RESOURCE_TYPE_RECORD_PREFIX, resourceTypeName);
	if (!pRecord)
	{
		CryLogAlways("Unrecognized resource type name %s ", resourceTypeName);
		return;
	}

	const int64 amt = std::atoll(pArgs->GetArg(2));
	const CryGUID resourceGUID = pRecord.GetGUID();

	std::vector<TComponentPtr<CEntityComponentResourceContainer>> containers;
	containers.reserve(16);

	IPlayer* pClientPlayer = gEnv->pGame->GetClientPlayer();
	if (pClientPlayer != nullptr)
	{
		SSolarSystemZoneHandle hSolarSystemZone = pClientPlayer->GetEntityPtr()->GetSolarSystemZone();
		SZoneQuery zoneQuery(
			SZoneObject::EType::ENTITY,
			hSolarSystemZone,
			PROFILE_GAME_CARGO,
			"ResourceContainerUtilities::DebugAddResourceToHighlighted");

		const double range = 1000.0;
		const Vec3d playerPos = pClientPlayer->GetEntityPtr()->GetWorldPos(EEntityWorldTransform::WithinGroup);
		zoneQuery.EnableSphereCulling(Sphere_tpl<double>(playerPos, range));

		gEnv->pEntitySystem->QueryEntities(
			zoneQuery,
			[&containers](const SZoneQueryObjectResult& rResult)
			{
				IEntity* pEntity = static_cast<IEntity*>(rResult.pObject);
				TComponentPtr<CEntityComponentResourceContainer> pc = pEntity->QueryComponent<CEntityComponentResourceContainer>();
				if (pc && pc->DebugIsHighlighted())
				{
					containers.push_back(pc);
				}
			},
			false);
	}

	TResourceValueMap valueMap;
	SResourceWithQuality<CryGUID> key(resourceGUID);
	valueMap.Set(key, amt);

	for (TComponentPtr<CEntityComponentResourceContainer>& pc : containers)
	{
		pc->DebugSendRemoteValueMap(valueMap);
	}
}
