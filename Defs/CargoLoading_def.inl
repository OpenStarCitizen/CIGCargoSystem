#pragma once

#include <ContainerPacking/ContainerPacking.h>
#include <CryCore/Assert/CryAssert.h>
#include <CryCore/StringHash.h>
#include <CryDataCore/DataCoreRecordRef.h>
#include <CryDataCore/IDataCore.h>
#include <CryLocalization/LocIdentifier.h>

struct SGameNotificationDockItemParams;

struct SAutoLoadingBoxSizeLoadingTime : public IDataCoreStructure
{
	float one_eighthSCU = 0.0f;
	float one_quarterSCU = 0.0f;
	float one_halfSCU = 0.0f;
	float oneSCU = 0.0f;
	float twoSCU = 0.0f;
	float fourSCU = 0.0f;
	float eightSCU = 0.0f;
	float sixteenSCU = 0.0f;
	float twentyFourSCU = 0.0f;
	float thirtyTwoSCU = 0.0f;

	static const char* TypeName()
	{
		return "AutoLoadingBoxSizeLoadingTime";
	}

	virtual const char* GetTypeName() const override
	{
		return TypeName();
	}

	static const CStringHash TypeNameHash()
	{
		static CStringHash hashId(TypeName());
		return hashId;
	}

	virtual const CStringHash GetTypeNameHash() const override
	{
		return TypeNameHash();
	}

	static const char* InheritsFromName()
	{
		return nullptr;
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return CStringHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SAutoLoadingBoxSizeLoadingTime> creator;
		static SDataCoreFieldDesc defs[11] =
		{
			{ "one_eighthSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, one_eighthSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "one_quarterSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, one_quarterSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "one_halfSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, one_halfSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "oneSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, oneSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "twoSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, twoSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "fourSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, fourSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "eightSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, eightSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "sixteenSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, sixteenSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "twentyFourSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, twentyFourSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "thirtyTwoSCU", offsetof(SAutoLoadingBoxSizeLoadingTime, thirtyTwoSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 10u, nullptr, bDoPostLoad, sizeof(SAutoLoadingBoxSizeLoadingTime));
	}

	float GetAutoLoadingLoadingTime(uint8 boxSize) const
	{
		switch (static_cast<ContainerPacking::EBoxSCUSize>(boxSize))
		{
		case ContainerPacking::EBoxSCUSize::None:
			return 0.0f;
		case ContainerPacking::EBoxSCUSize::One:
			return oneSCU;
		case ContainerPacking::EBoxSCUSize::Two:
			return twoSCU;
		case ContainerPacking::EBoxSCUSize::Four:
			return fourSCU;
		case ContainerPacking::EBoxSCUSize::Eight:
			return eightSCU;
		case ContainerPacking::EBoxSCUSize::Sixteen:
			return sixteenSCU;
		case ContainerPacking::EBoxSCUSize::TwentyFour:
			return twentyFourSCU;
		case ContainerPacking::EBoxSCUSize::ThirtyTwo:
			return thirtyTwoSCU;
		default:
			CRY_ASSERT_MESSAGE(false, "Unknown box size");
			return 0.0f;
		}
	}
};

struct SCargoLoadingNotificationParams : public IDataCoreStructure
{
	CLocIdentifier message;
	float screenTimer = 0.0f;
	float hurryScreenTime = 0.0f;
	bool disabled = false;
	DataCoreRecordRef<SGameNotificationDockItemParams> DockNotificationParamsOverride;

	static const char* TypeName()
	{
		return "CargoLoadingNotificationParams";
	}

	virtual const char* GetTypeName() const override
	{
		return TypeName();
	}

	static const CStringHash TypeNameHash()
	{
		static CStringHash hashId(TypeName());
		return hashId;
	}

	virtual const CStringHash GetTypeNameHash() const override
	{
		return TypeNameHash();
	}

	static const char* InheritsFromName()
	{
		return nullptr;
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return CStringHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SCargoLoadingNotificationParams> creator;
		static SDataCoreFieldDesc defs[6] =
		{
			{ "message", offsetof(SCargoLoadingNotificationParams, message), sizeof(CLocIdentifier), eDCFT_LocID, false, nullptr },
			{ "screenTimer", offsetof(SCargoLoadingNotificationParams, screenTimer), sizeof(float), eDCFT_Single, false, nullptr },
			{ "hurryScreenTime", offsetof(SCargoLoadingNotificationParams, hurryScreenTime), sizeof(float), eDCFT_Single, false, nullptr },
			{ "disabled", offsetof(SCargoLoadingNotificationParams, disabled), sizeof(bool), eDCFT_Boolean, false, nullptr },
			{ "DockNotificationParamsOverride", offsetof(SCargoLoadingNotificationParams, DockNotificationParamsOverride), sizeof(DataCoreRecordRef<SGameNotificationDockItemParams>), eDCFT_Reference, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 5u, nullptr, bDoPostLoad, sizeof(SCargoLoadingNotificationParams));
	}
};

struct SGlobalCargoLoadingParams : public IDataCoreStructure
{
	float vehicleVelocityEpsilon = 0.0f;
	float vehicleMovementTimeLimit = 0.0f;
	float uiDisplayTimeLimit = 0.0f;
	float revokeTimeDelay = 0.0f;
	float uiTimeRemainingForTimeOutWarning = 0.0f;
	float forfeitTimeBuffer = 0.0f;
	float initialMovementHintTimeBuffer = 0.0f;
	float cargoDeckLoadingTimePerSCU = 0.0f;
	float autoLoadingBaseLoadingTime = 0.0f;
	float autoLoadingBaseUnloadingTime = 0.0f;
	SAutoLoadingBoxSizeLoadingTime autoLoadingBoxSizeLoadingTime;
	SAutoLoadingBoxSizeLoadingTime autoLoadingBoxSizeUnloadingTime;
	SCargoLoadingNotificationParams warningCargoRemoval;
	SCargoLoadingNotificationParams notifyCargoRemoval;
	SCargoLoadingNotificationParams reminderRetrieveCargoFromLoadingArea;
	SCargoLoadingNotificationParams notifyCargoTransferred;
	SCargoLoadingNotificationParams notifyCargoTransferInterruptedObstruction;
	SCargoLoadingNotificationParams notifyCargoTransferInterruptedShipMoving;
	SCargoLoadingNotificationParams notifyCargoTransferInterruptedGeneric;
	SCargoLoadingNotificationParams notifyCargoTransferResumed;
	SCargoLoadingNotificationParams notifyLoadingAreaRevokedTimeout;
	SCargoLoadingNotificationParams notifyLoadingAreaRevokedGeneric;

	static const char* TypeName()
	{
		return "GlobalCargoLoadingParams";
	}

	virtual const char* GetTypeName() const override
	{
		return TypeName();
	}

	static const CStringHash TypeNameHash()
	{
		static CStringHash hashId(TypeName());
		return hashId;
	}

	virtual const CStringHash GetTypeNameHash() const override
	{
		return TypeNameHash();
	}

	static const char* InheritsFromName()
	{
		return nullptr;
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return CStringHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SGlobalCargoLoadingParams> creator;
		static SDataCoreFieldDesc defs[23] =
		{
			{ "vehicleVelocityEpsilon", offsetof(SGlobalCargoLoadingParams, vehicleVelocityEpsilon), sizeof(float), eDCFT_Single, false, nullptr },
			{ "vehicleMovementTimeLimit", offsetof(SGlobalCargoLoadingParams, vehicleMovementTimeLimit), sizeof(float), eDCFT_Single, false, nullptr },
			{ "uiDisplayTimeLimit", offsetof(SGlobalCargoLoadingParams, uiDisplayTimeLimit), sizeof(float), eDCFT_Single, false, nullptr },
			{ "revokeTimeDelay", offsetof(SGlobalCargoLoadingParams, revokeTimeDelay), sizeof(float), eDCFT_Single, false, nullptr },
			{ "uiTimeRemainingForTimeOutWarning", offsetof(SGlobalCargoLoadingParams, uiTimeRemainingForTimeOutWarning), sizeof(float), eDCFT_Single, false, nullptr },
			{ "forfeitTimeBuffer", offsetof(SGlobalCargoLoadingParams, forfeitTimeBuffer), sizeof(float), eDCFT_Single, false, nullptr },
			{ "initialMovementHintTimeBuffer", offsetof(SGlobalCargoLoadingParams, initialMovementHintTimeBuffer), sizeof(float), eDCFT_Single, false, nullptr },
			{ "cargoDeckLoadingTimePerSCU", offsetof(SGlobalCargoLoadingParams, cargoDeckLoadingTimePerSCU), sizeof(float), eDCFT_Single, false, nullptr },
			{ "autoLoadingBaseLoadingTime", offsetof(SGlobalCargoLoadingParams, autoLoadingBaseLoadingTime), sizeof(float), eDCFT_Single, false, nullptr },
			{ "autoLoadingBaseUnloadingTime", offsetof(SGlobalCargoLoadingParams, autoLoadingBaseUnloadingTime), sizeof(float), eDCFT_Single, false, nullptr },
			{ "autoLoadingBoxSizeLoadingTime", offsetof(SGlobalCargoLoadingParams, autoLoadingBoxSizeLoadingTime), sizeof(SAutoLoadingBoxSizeLoadingTime), eDCFT_Class, false, nullptr },
			{ "autoLoadingBoxSizeUnloadingTime", offsetof(SGlobalCargoLoadingParams, autoLoadingBoxSizeUnloadingTime), sizeof(SAutoLoadingBoxSizeLoadingTime), eDCFT_Class, false, nullptr },
			{ "warningCargoRemoval", offsetof(SGlobalCargoLoadingParams, warningCargoRemoval), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "notifyCargoRemoval", offsetof(SGlobalCargoLoadingParams, notifyCargoRemoval), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "reminderRetrieveCargoFromLoadingArea", offsetof(SGlobalCargoLoadingParams, reminderRetrieveCargoFromLoadingArea), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "notifyCargoTransferred", offsetof(SGlobalCargoLoadingParams, notifyCargoTransferred), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "notifyCargoTransferInterruptedObstruction", offsetof(SGlobalCargoLoadingParams, notifyCargoTransferInterruptedObstruction), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "notifyCargoTransferInterruptedShipMoving", offsetof(SGlobalCargoLoadingParams, notifyCargoTransferInterruptedShipMoving), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "notifyCargoTransferInterruptedGeneric", offsetof(SGlobalCargoLoadingParams, notifyCargoTransferInterruptedGeneric), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "notifyCargoTransferResumed", offsetof(SGlobalCargoLoadingParams, notifyCargoTransferResumed), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "notifyLoadingAreaRevokedTimeout", offsetof(SGlobalCargoLoadingParams, notifyLoadingAreaRevokedTimeout), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{ "notifyLoadingAreaRevokedGeneric", offsetof(SGlobalCargoLoadingParams, notifyLoadingAreaRevokedGeneric), sizeof(SCargoLoadingNotificationParams), eDCFT_Class, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 22u, nullptr, bDoPostLoad, sizeof(SGlobalCargoLoadingParams));
	}
};
