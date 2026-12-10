#include "pch.h"
#include "Core/EntityComponentCargoInterface.h"

#include <CryCore/Events/UI/HudEvents.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CryEntitySystem/ISerializedComponent.h>
#include <CryGame/HintSystem/IHintSystem.h>
#include <CryGame/IActor.h>
#include <CryGame/IGame.h>
#include <CryGame/IGameFramework.h>
#include <CryGame/Vehicles/IVehicle.h>
#include <ICIGCargoSystem/Defs/CargoLoading_def.inl>
#include <IGameDll/IDockingHubComponent.h>
#include <IGameDll/IEntityComponentCargoController.h>
#include <functional>

CIGInplaceTrie<EComponentTypeIndex>::SEntry SCargoInterfaceParams::GetComponentIdFromRecord() const
{
	return gEnv->pEntityComponentSystem->GetComponentId("EntityComponentCargoInterface");
}

const char* SCargoInterfaceParams::GetTypeName() const
{
	return TypeName();
}

const CStringHash SCargoInterfaceParams::TypeNameHash()
{
	static CStringHash hashId(TypeName());
	return hashId;
}

const CStringHash SCargoInterfaceParams::GetTypeNameHash() const
{
	return TypeNameHash();
}

const char* SCargoInterfaceParams::GetInheritsFromName() const
{
	return InheritsFromName();
}

const CStringHash SCargoInterfaceParams::InheritsFromNameHash()
{
	return SDataCoreComponentParams::TypeNameHash();
}

const CStringHash SCargoInterfaceParams::GetInheritsFromNameHash() const
{
	return InheritsFromNameHash();
}

void SCargoInterfaceParams::Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
{
	static SRecordCreator<SCargoInterfaceParams> creator;
	static SDataCoreFieldDesc defs[1] = { {} };
	pDC->RegisterStruct(typeName, &creator, defs, 0u, "DataForgeComponentParams", bDoPostLoad, sizeof(SCargoInterfaceParams));
}

struct EntityComponentCargoInterfaceAutoRegComponent : public SAutoRegisterDataCoreComponent
{
	virtual void RegisterComponent() override
	{
		static SComponentCreator<CEntityComponentCargoInterface> _creator(32);
		IComponent::RegisterComponentFactory(&_creator);
	}

	virtual void RegisterParams() override
	{
		CRY_ASSERT_MESSAGE(IDataCoreStructureAutoRegister::IsRegistering(), "Datacore Structs must be registered using DC_DECLARE_AUTO_REGISTER macro block!");
		CRY_ASSERT_MESSAGE(GetISystem() && GetISystem()->GetIDataCore(), "Modules loaded before Datacore (including CryCommon) cannot use DC_DECLARE_AUTO_REGISTER. Please register struct in appropriate module");
		IDataCore* pDC = gEnv->pSystem->GetIDataCore();
		SCargoInterfaceParams::Register("CargoInterfaceParams", pDC, false);
	}
};

static EntityComponentCargoInterfaceAutoRegComponent g__EntityComponentCargoInterfaceAutoRegComponent;

CEntityComponentCargoInterface::CEntityComponentCargoInterface()
	: m_rmSvRequestInventory(this, &CEntityComponentCargoInterface::SvRequestInventory)
	, m_rmClRequestInventory(this, &CEntityComponentCargoInterface::ClRequestInventory)
	, m_rmClCargoHint(this, &CEntityComponentCargoInterface::ClCargoHint)
	, m_rmClSendCargoStatusNotification(this, &CEntityComponentCargoInterface::ClSendCargoStatusNotification)
	, m_pLoadingParams(nullptr)
{
}

void CEntityComponentCargoInterface::PostInitialize()
{
	TComponentPtr<ISerializedComponent> pSerializedComponent = QueryComponent<ISerializedComponent>();
	if (!pSerializedComponent)
	{
		CryFatalError("CEntityComponentCargoInterface requires a serialized component.");
	}

	pSerializedComponent->RegisterRemoteMethod(
		m_rmSvRequestInventory,
		SSerializedRemoteMethodParams(CryStringT<char>("SvRequestInventory"), m_componentID, static_cast<ESerializedRemoteMethodDirection>(2), ESerializedRemoteMethodLocal::IfSinglePlayer));
	pSerializedComponent->RegisterRemoteMethod(
		m_rmClRequestInventory,
		SSerializedRemoteMethodParams(CryStringT<char>("ClRequestInventory"), m_componentID, ESerializedRemoteMethodDirection::Multicast, ESerializedRemoteMethodLocal::IfSinglePlayer));
	pSerializedComponent->RegisterRemoteMethod(
		m_rmClCargoHint,
		SSerializedRemoteMethodParams(CryStringT<char>("ClCargoHint"), m_componentID, ESerializedRemoteMethodDirection::Multicast, ESerializedRemoteMethodLocal::IfSinglePlayer));
	pSerializedComponent->RegisterRemoteMethod(
		m_rmClSendCargoStatusNotification,
		SSerializedRemoteMethodParams(CryStringT<char>("ClSendCargoStatusNotification"), m_componentID, ESerializedRemoteMethodDirection::Multicast, ESerializedRemoteMethodLocal::IfSinglePlayer));

	pSerializedComponent->RegisterVariable(
		m_serverLoadingAreaCargoRevokedWarningActive,
		SSerializedVariableParams(CryStringT<char>("RevokedWarningActive"), m_componentID, eSVF_Type_Network),
		nullptr,
		CigFunction<void()>(std::bind(&CEntityComponentCargoInterface::OnSetLoadingAreaCargoRevokedWarningActive, this)));

	IWarehouseManager& warehouseManager = gEnv->pCargoSystem->GetWarehouseManager();
	m_pLoadingParams = warehouseManager.GetGlobalCargoLoadingParams();
}

void CEntityComponentCargoInterface::HandleComponentEvent(const SCEvt_Warehouse_Order_Forfeit& evt)
{
	bool isWarningActive = false;
	if (evt.type == EWarehouseForfeitType::WarnExiting)
	{
		m_rmClSendCargoStatusNotification(EWarehouseForfeitType::WarnExiting, evt.playerId);
		isWarningActive = true;
	}
	else if (evt.type == EWarehouseForfeitType::forfeit)
	{
		m_rmClSendCargoStatusNotification(evt.type, evt.playerId);
	}

	IEntity* pPlayerEntity = gEnv->pEntitySystem->GetEntity(evt.playerId);
	TComponentPtr<IActor> pActor = pPlayerEntity != nullptr ? pPlayerEntity->GetComponent<IActor>() : TComponentPtr<IActor>();
	IVehicle* pZoneVehicle = pActor.get()->GetZoneVehicle();
	if (pZoneVehicle == nullptr)
	{
		return;
	}

	const IEntityPtr pDriverEntity = pZoneVehicle->GetDriverEntity();
	if (evt.playerId != pDriverEntity.GetId())
	{
		return;
	}

	SLoadingCargoRevokedWarningActive& warningState = m_serverLoadingAreaCargoRevokedWarningActive.Write();
	warningState.active = isWarningActive;
	warningState.vehicleId = pZoneVehicle->GetEntityId();
}

void CEntityComponentCargoInterface::SvRequestInventory(uint64 requestId, EntityId vehicleId)
{
	IEntityPtr pThis = m_pEntityPtr;
	if (!pThis)
	{
		return;
	}

	gEnv->pCargoSystem->AsyncGetTotalCargoCapacityAndOccupancy(
		vehicleId,
		[this, pThis, vehicleId, requestId](uint64 capacityAndOccupancyRequestId, ECargoQueryCapacityResult capacityAndOccupancyQueryResult, const SCargoAmount& totalCapacity, const SCargoAmount& totalOccupancyRaw, const SCargoAmount& totalOccupancyEffective, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerNodes, std::vector<SGridCapacityAndOccupancy>&& gridCapacities)
		{
			if (!pThis)
			{
				return;
			}

			if (capacityAndOccupancyQueryResult != ECargoQueryCapacityResult::Success)
			{
				m_rmClRequestInventory(
					requestId,
					static_cast<EInventoryContainerRequestResult>(1),
					std::vector<EntityId>(),
					std::vector<SInventoryContainerManagerData>(),
					std::map<EntityId, std::vector<SGridBox>>(),
					std::vector<EntityGraph::SPersistentEntityData>(),
					totalCapacity,
					totalOccupancyRaw,
					totalOccupancyEffective);
				return;
			}

			const SCargoAmount capacity = totalCapacity;
			const SCargoAmount occupancyRaw = totalOccupancyRaw;
			const SCargoAmount occupancyEffective = totalOccupancyEffective;
			gEnv->pCargoSystem->AsyncGetCargo_DGS(
				vehicleId,
				[this, pThis, requestId, capacity, occupancyRaw, occupancyEffective](uint64 cargoRequestId, EInventoryContainerRequestResult result, std::vector<EntityId>&& containerIds, std::vector<SInventoryContainerManagerData>&& data, std::map<EntityId, std::vector<SGridBox>>&& occlusions, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerData)
				{
					if (!pThis)
					{
						return;
					}
					m_rmClRequestInventory(requestId, result, std::move(containerIds), std::move(data), std::move(occlusions), std::move(looseContainerData), capacity, occupancyRaw, occupancyEffective);
				});
		});
}

void CEntityComponentCargoInterface::ClRequestInventory(uint64 requestId, EInventoryContainerRequestResult result, std::vector<EntityId>&& containerIds, std::vector<SInventoryContainerManagerData>&& data, std::map<EntityId, std::vector<SGridBox>>&& occlusions, std::vector<EntityGraph::SPersistentEntityData>&& looseContainerData, SCargoAmount capacity, SCargoAmount occupancyRaw, SCargoAmount occupancyEffective)
{
	gEnv->pCargoSystem->GetCargoResponse_Client(requestId, result, std::move(containerIds), std::move(data), std::move(occlusions), std::move(looseContainerData), capacity, occupancyRaw, occupancyEffective);
}

void CEntityComponentCargoInterface::ClCargoHint(int32 type)
{
	IGameFramework* pGameFramework = gEnv->pGame->GetIGameFramework();
	IHintSystem* pHintSystem = pGameFramework->GetHintSystem();
	pHintSystem->QueueEvent(static_cast<EHintEventType::Enum>(type), EntityId(), false);
}

void CEntityComponentCargoInterface::ClSendCargoStatusNotification(EWarehouseForfeitType forfeitType, EntityId playerId)
{
	const SCargoLoadingNotificationParams* pNotificationParams = nullptr;
	if (forfeitType == EWarehouseForfeitType::WarnExiting)
	{
		pNotificationParams = &m_pLoadingParams->warningCargoRemoval;
	}
	else if (forfeitType == EWarehouseForfeitType::forfeit)
	{
		pNotificationParams = &m_pLoadingParams->notifyCargoRemoval;
	}
	else
	{
		return;
	}

	if (pNotificationParams == nullptr || pNotificationParams->disabled)
	{
		return;
	}

	SHUDNotificationOptions options;
	options.notificationType = EHUDNotificationType::Default;
	options.screenTime = pNotificationParams->screenTimer;
	options.notificationParams = pNotificationParams->DockNotificationParamsOverride;

	const CLocIdentifier* pMessage = &pNotificationParams->message;
	CRY_ASSERT(pMessage != nullptr);
	const CLocString message(*pMessage);

	IEntity* pPlayerEntity = gEnv->pEntitySystem->GetEntity(playerId);
	if (pPlayerEntity == nullptr)
	{
		return;
	}

	TComponentPtr<IDockingHubComponent> pDockingHub = pPlayerEntity->GetComponent<IDockingHubComponent>();
	if (!pDockingHub)
	{
		return;
	}

	SHUDEvent_GeneralNotification notificationEvent;
	notificationEvent.message = message;
	notificationEvent.options = options;
	pDockingHub->m_legacyEventSystem.GetEventSystem().QueueEvent(notificationEvent);
}

void CEntityComponentCargoInterface::OnSetLoadingAreaCargoRevokedWarningActive()
{
	if (!gEnv->bClient)
	{
		return;
	}

	const SLoadingCargoRevokedWarningActive& warningState = m_serverLoadingAreaCargoRevokedWarningActive.Get();
	SCEvt_SetCargoRevokeWarning evt;
	evt.active = warningState.active;
	TComponentPtr<IEntityComponentCargoController> pCargoController = IComponent::QueryComponent<IEntityComponentCargoController>(warningState.vehicleId);
	if (pCargoController.get() == nullptr)
	{
		return;
	}
	gEnv->pEntitySystem->QueueEventToComponent(pCargoController.get(), evt);
}

void CEntityComponentCargoInterface::SendCargoHintToPlayer(EntityId playerId, EHintEventType::Enum type)
{
	if (type == static_cast<EHintEventType::Enum>(0))
	{
		return;
	}

	IEntityPtr pPlayerEntity = gEnv->pEntitySystem->GetEntityPtr(playerId);
	if (!pPlayerEntity)
	{
		return;
	}

	TComponentPtr<CEntityComponentCargoInterface> pCIF = pPlayerEntity->GetComponent<CEntityComponentCargoInterface>();
	if (pCIF.get() != nullptr)
	{
		SCEvt_Cargo_Hint evt(static_cast<int32>(type));
		gEnv->pEntitySystem->QueueEventToComponent(pCIF.get(), evt);
	}
	else
	{
		CIG_DATA_ASSERT_MESSAGE(pCIF, "Player Record", EDevTeam::Design, "Player record missing component %s.", "CargoInterfaceParams");
	}
}
