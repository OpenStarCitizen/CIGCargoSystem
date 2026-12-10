#pragma once

#include <CryCore/CryString.h>
#include <CryCore/StringHash.h>
#include <CryDataCore/DataCoreRecordRef.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/EntityId.h>
#include <CryEntitySystem/IComponentPtr.h>
#include <CrySerialization/Serialized.h>
#include <ICIGCargoSystem/CargoUnits.h>
#include <IGameDll/IInventoryContainerManager.h>
#include <map>
#include <vector>

struct IVehicle;
struct SResourceType;

enum class ECargoAddResourcesResult : int32
{
	Success = 0,
	UnknownError = 1,
	InsufficientStorage = 2,
	NonAuthoritative = 3,
	ResourceTypeInvalid = 4,
	ResourceQuantityInvalid = 5,
	ResourceQualityInvalid = 6,
	CapacityQueryFailed = 7,
	QueryCargoFailed = 8,
	CargoCapacityAndGetGridMismatch = 9,
	CargoItemCreationFailed = 10,
	BatchInitializeResourceContainersFailed = 11,
	MissingGlobalCommodityData = 12,
	InvalidParentEntityId = 13,
	PackingError = 14
};

enum class ECargoQueryCapacityResult : int32
{
	Success = 0,
	MissingInventoryContainerComponent = 1,
	CargoGridEntityQueryFailed = 2,
	QueryCargoFailed = 3,
	CargoCapacityAndGetCargoMismatch = 4,
	RawOccupancyGreaterThanCapacity = 5,
	EffectiveOccupancyGreaterThanCapacity = 6,
	NoCargoContainersFound = 7,
	InvalidParentEntityId = 8
};

enum class ECargoRemoveResourcesResult : int32
{
	Success = 0,
	UnknownError = 1,
	InsufficientOccupancy = 2,
	InsufficientLooseItems = 3,
	NonAuthoritative = 4,
	ResourceTypeInvalid = 5,
	ResourceQuantityInvalid = 6,
	QueryCargoFailed = 7,
	InvalidParentEntityId = 8,
	ContainerRemovalFailed = 9,
	LooseRemovalFailed = 10,
	UnpackingError = 11,
	AutoUnloadError = 12,
	RemoveSplitResourcesFailed = 13,
	AddSplitResourcesFailed = 14
};

enum class ECargoGridLockSource : int32
{
	DebugOne = 0,
	DebugTwo = 1,
	CargoController = 2,
	SalvageController = 3,
	LAST = 4,
	FIRST = 0,
	COUNT = 4,
	UNDEFINED = 4
};

enum class ECargoPackingResult : int32
{
	Success = 0,
	BoxesCantFit = 1,
	InitialFreeSpaceGenerationFailed = 2,
	UndefinedBlockSearchState = 3,
	MissingGlobalCommodityData = 4,
	CargoGridClassInvalid = 5,
	CargoGridEntryClassInvalid = 6,
	CargoGridDimensionTooLarge = 7,
	CargoGridDimensionNonSCUAligned = 8,
	CargoGridVolumeTooLarge = 9,
	CargoGridEntryInvalidRank = 10,
	CargoGridOccupancyExceedsCapacity = 11,
	InvalidResourceCrateClass = 12,
	InvalidResourceAmount = 13,
	CargoGridNotFound = 14,
	InternalLogicError = 15,
	ResourcesNotFound = 16
};

enum class ECargoDebugRequestMode : int32
{
	kAmount = 0,
	kPercent = 1,
	kAll = 2,
	kNone = 3
};

namespace ECargoRemovedReason
{
	enum Enum : int32
	{
		Sold = 0,
		Refined = 1,
		Jettisoned = 2,
		Exploded = 3,
		LAST = 4,
		FIRST = 0,
		COUNT = 4,
		UNDEFINED = 4
	};
}

struct SCargoResource
{
	DataCoreRecordRef<SResourceType> resource;
	float capacity = 0.0f;
};

struct SCargoDeliveryResult
{
	std::vector<EntityId> handledEntities;
};

struct SGridCapacityAndOccupancy
{
	EntityId cargoGridId;
	CryGUID cargoGridClass;
	std::vector<SInventoryContainerManagerEntry> containerEntries;
	std::vector<SGridBox> occlusions;
	SCargoAmount capacity;
	SCargoAmount occupancy_Raw;
	SCargoAmount occupancy_Effective;
};

struct SDebugVehicleExtraData
{
	bool isDestroyed = false;
	bool isStored = false;
};

SERIALIZE_STRUCT(SDebugVehicleExtraData, isDestroyed, isStored);

struct SDebugPlayerVehicleInfo
{
	EntityId vehicleId;
	TComponentPtr<IVehicle> vehiclePtr;
	uint32 boxCapacity = 0;
	CryStringT<char> vehicleName;
	bool bUnstowed = false;
	SDebugVehicleExtraData extraData;
};

enum class ECargoFaceStackingSupport : int32
{
	StackAll = 0,
	StackSelf = 1,
	StackNone = 2,
	LAST = 3,
	FIRST = 0,
	COUNT = 3,
	UNDEFINED = 3
};

namespace SCargoFaceStackingSupport
{
	inline std::map<CryStringT<char>, int>* DataCoreGetEnums()
	{
		static std::map<CryStringT<char>, int> values =
		{
			{ "StackAll", static_cast<int>(ECargoFaceStackingSupport::StackAll) },
			{ "StackSelf", static_cast<int>(ECargoFaceStackingSupport::StackSelf) },
			{ "StackNone", static_cast<int>(ECargoFaceStackingSupport::StackNone) },
			{ "UNDEFINED", static_cast<int>(ECargoFaceStackingSupport::UNDEFINED) }
		};
		return &values;
	}
}

struct SCargoGridOccupantFace : public IDataCoreStructure
{
	bool faceUpwardAllowed = false;
	ECargoFaceStackingSupport stackingSupport = ECargoFaceStackingSupport::StackAll;

	static const char* TypeName()
	{
		return "CargoGridOccupantFace";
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
		static SRecordCreator<SCargoGridOccupantFace> creator;
		static SDataCoreFieldDesc defs[3] =
		{
			{ "faceUpwardAllowed", offsetof(SCargoGridOccupantFace, faceUpwardAllowed), sizeof(bool), eDCFT_Boolean, false, nullptr },
			{ "stackingSupport", offsetof(SCargoGridOccupantFace, stackingSupport), sizeof(ECargoFaceStackingSupport), eDCFT_Enum, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 2u, nullptr, bDoPostLoad, sizeof(SCargoGridOccupantFace));
	}
};

struct SCargoGridOccupantProperties : public SEntityClassStaticDataParams
{
	SCargoGridOccupantFace Top;
	SCargoGridOccupantFace Bottom;
	SCargoGridOccupantFace Front;
	SCargoGridOccupantFace Back;
	SCargoGridOccupantFace Right;
	SCargoGridOccupantFace Left;

	static const char* TypeName()
	{
		return "CargoGridOccupantProperties";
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
		return "EntityClassStaticDataParams";
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return SEntityClassStaticDataParams::TypeNameHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SCargoGridOccupantProperties> creator;
		static SDataCoreFieldDesc defs[7] =
		{
			{ "Top", offsetof(SCargoGridOccupantProperties, Top), sizeof(SCargoGridOccupantFace), eDCFT_Class, false, nullptr },
			{ "Bottom", offsetof(SCargoGridOccupantProperties, Bottom), sizeof(SCargoGridOccupantFace), eDCFT_Class, false, nullptr },
			{ "Front", offsetof(SCargoGridOccupantProperties, Front), sizeof(SCargoGridOccupantFace), eDCFT_Class, false, nullptr },
			{ "Back", offsetof(SCargoGridOccupantProperties, Back), sizeof(SCargoGridOccupantFace), eDCFT_Class, false, nullptr },
			{ "Right", offsetof(SCargoGridOccupantProperties, Right), sizeof(SCargoGridOccupantFace), eDCFT_Class, false, nullptr },
			{ "Left", offsetof(SCargoGridOccupantProperties, Left), sizeof(SCargoGridOccupantFace), eDCFT_Class, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 6u, "EntityClassStaticDataParams", bDoPostLoad, sizeof(SCargoGridOccupantProperties));
	}
};
