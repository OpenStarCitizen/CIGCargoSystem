#pragma once

#include <CryCore/Containers/AccumulatingMap.h>
#include <CryCore/Containers/CigTmpMap.h>
#include <CryCore/Containers/CigTmpVector.h>
#include <CryCore/Containers/VectorMap.h>
#include <CryCore/CryString.h>
#include <CryCore/FixedString.h>
#include <CryCore/Serialization/SerializedMacros.h>
#include <CryCore/Serialization/SerializedVariableKey.h>
#include <CryDataCore/DataCoreRecordRef.h>
#include <CryEntitySystem/IEntity.h>
#include <CryEntitySystem/IEntitySnapshot.h>
#include <CrySystem/IConsole.h>
#include <Crafting/MaterialQuality.h>
#include <Crafting/MaterialWithQuality.h>
#include <EASTL/span.h>
#include <FreeFormVariables/FreeFormVariable.h>
#include <ICIGCargoSystem/Defs/ResourceTypeDatabase_def.inl>
#include <memory>
#include <utility>
#include <vector>

struct SResourceContainerParams;
struct SResourceType;
struct SResourceTypeDatabase;
struct SResourceTypeGroup;

enum class EResourceContainerValue : uint32
{
	INVALID = 0xFFFFFFFFu,
};

enum class EResourceContainerResult : int32
{
	Success = 0,
	Error_FailedToLock = 1,
	Error_ServiceFailure = 2,
	Error_NotRegistered = 3,
	Error_AlreadyRegistered = 4,
	Error_CapacityOverflow = 5,
	Error_OccupancyNegative = 6,
	Error_ResourcesNotAllowed = 7,
	Error_InvalidRequest = 8,
	Error_GettingCapacityOccupancy = 9,
	Error_TriedToModifyImmutableContainer = 10,
	UNDEFINED = 11,
};

enum class EResourceContainerAction : uint32
{
	Clear = 0,
	ClearAndSet = 1,
	Set = 2,
	Add = 3,
	LAST = 4,
	FIRST = 0,
	COUNT = 4,
	UNDEFINED = 4,
};

enum class EResourceContainerState : uint32
{
	None = 0,
	FreeFormVariableAccess = 1,
	SerializedVariableAccess = 2,
	LocalOnlySerializedVariableAccess = 3,
	LAST = 4,
	FIRST = 0,
	COUNT = 4,
	UNDEFINED = 4,
};

enum class EResourceContainerDebugDrawMode : int32
{
	info = 0,
	target = 1,
	none = 2,
};

namespace SResourceContainerAction
{
	inline const char* FromEnum(EResourceContainerAction e, const char* def = "UNDEFINED")
	{
		switch (e)
		{
		case EResourceContainerAction::Clear:
			return "Clear";
		case EResourceContainerAction::ClearAndSet:
			return "ClearAndSet";
		case EResourceContainerAction::Set:
			return "Set";
		case EResourceContainerAction::Add:
			return "Add";
		default:
			return def;
		}
	}
}

namespace SResourceContainerState
{
	inline const char* FromEnum(EResourceContainerState e, const char* def = "UNDEFINED")
	{
		switch (e)
		{
		case EResourceContainerState::None:
			return "None";
		case EResourceContainerState::FreeFormVariableAccess:
			return "FreeFormVariableAccess";
		case EResourceContainerState::SerializedVariableAccess:
			return "SerializedVariableAccess";
		case EResourceContainerState::LocalOnlySerializedVariableAccess:
			return "LocalOnlySerializedVariableAccess";
		default:
			return def;
		}
	}

	inline EResourceContainerState FromType(uint32 e, EResourceContainerState invalid = EResourceContainerState::UNDEFINED)
	{
		if (e >= static_cast<uint32>(EResourceContainerState::COUNT))
		{
			return invalid;
		}
		return static_cast<EResourceContainerState>(e);
	}

	inline bool InRange(EResourceContainerState e)
	{
		return static_cast<uint32>(e) < static_cast<uint32>(EResourceContainerState::COUNT);
	}

	inline uint32 ToUnderlyingType(EResourceContainerState e)
	{
		return static_cast<uint32>(e);
	}
}

template <typename TResourceId>
struct SResourceWithQuality : public Crafting::SMaterialWithQuality<TResourceId>
{
	SResourceWithQuality() = default;

	explicit SResourceWithQuality(const TResourceId& id)
		: Crafting::SMaterialWithQuality<TResourceId>(id)
	{
	}

	SResourceWithQuality(const TResourceId& id, const Crafting::SMaterialQuality& quality)
		: Crafting::SMaterialWithQuality<TResourceId>(id, quality)
	{
	}

	const TResourceId& GetResource() const
	{
		return this->GetMaterial();
	}
};

SERIALIZE_STRUCT(SResourceWithQuality<CryGUID>, m_materialId, m_quality);
SERIALIZE_STRUCT_LOCKED(SResourceWithQuality<uint32>, m_materialId, m_quality);

using TResourceValueMap = AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, VectorMap<SResourceWithQuality<CryGUID>, int64>>;
using TResourceValueTmpMap = AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, std::map<SResourceWithQuality<CryGUID>, int64, std::less<SResourceWithQuality<CryGUID>>, TempAllocator<std::pair<const SResourceWithQuality<CryGUID>, int64>>>>;
using TResourceCrcMap = VectorMap<SResourceWithQuality<uint32>, int64>;

struct SResourceContainerInitArgs
{
	SResourceContainerInitArgs(
		const SResourceContainerParams* _pResourceContainerParams,
		const EntityId _entityId,
		eastl::span<const uint32> _locationIds,
		bool _generateRandomQuality)
		: pResourceContainerParams(_pResourceContainerParams)
		, entityId(_entityId)
		, locationIds(_locationIds)
		, generateRandomQuality(_generateRandomQuality)
	{
	}

	const SResourceContainerParams* pResourceContainerParams;
	const EntityId entityId;
	const eastl::span<const uint32> locationIds;
	bool generateRandomQuality;
};

struct SResourceValueState
{
	enum EVersion : uint32
	{
		INIT = 1,
	};

	static constexpr uint32 kUninitialized = 0;

	SResourceValueState() = default;

	SResourceValueState(const TResourceValueMap& other, EVersion initVersion)
		: version(static_cast<uint32>(initVersion))
		, map(other)
	{
	}

	SResourceValueState(const TResourceValueMap& other, const uint32 _version)
		: version(_version)
		, map(other)
	{
	}

	SResourceValueState(const TResourceCrcMap& other, const uint32 _version);

	const TResourceValueMap& ReadMap() const
	{
		return map;
	}

	TResourceValueMap& WriteMap();
	bool IsInitialized() const;
	uint32 GetVersion() const;
	void IncrementVersion();
	void AdjustValueMap(const SResourceContainerInitArgs& resourceContainerInitArgs);

	uint32 version = kUninitialized;

private:
	TResourceValueMap map;
};

struct SResourceCrcState
{
	SResourceCrcState() = default;

	SResourceCrcState(const TResourceCrcMap& other, SResourceValueState::EVersion initVersion)
		: version(static_cast<uint32>(initVersion))
		, crcMap(other)
	{
	}

	SResourceCrcState(const TResourceValueMap& other, SResourceValueState::EVersion initVersion);
	SResourceCrcState(const TResourceValueMap& other, const uint32 _version);

	uint32 version = 0;
	TResourceCrcMap crcMap;
};

SERIALIZE_STRUCT_LOCKED(SResourceCrcState, version, crcMap);

struct SEntityIdComponentIdPair
{
	SEntityIdComponentIdPair()
		: entityId(INVALID_ENTITYID)
		, componentIdHash(static_cast<uint64>(-1))
	{
	}

	SEntityIdComponentIdPair(EntityId _entityId, uint64 _componentIdHash)
		: entityId(_entityId)
		, componentIdHash(_componentIdHash)
	{
	}

	EntityId entityId;
	uint64 componentIdHash;
};

SERIALIZE_STRUCT(SEntityIdComponentIdPair, entityId, componentIdHash);

inline constexpr SSerializedVariableKey<SResourceCrcState, eSVF_Type_Network | eSVF_Type_Persistence | eSVF_Type_LTPBacked> RC_SERIALIZED_MAP_NAME("rsrccntr.map");
inline constexpr const char* kResourceContainerValueMapName = "rccntr.valueMap";
extern CFreeFormVariable<SResourceCrcState> g_resourceContainerFreeFormMap;

class SResourceTypesAutoComplete : public IConsoleArgumentAutoComplete
{
public:
	virtual int GetCount(int argumentIndex, const CryStringT<char>& previousCommandLine) const override;
	virtual const char* GetValue(int index, int argumentIndex, const CryStringT<char>& previousCommandLine) const override;

private:
	mutable std::vector<std::pair<CryStringT<char>, CryGUID>> m_resources;
};

namespace ResourceContainerUtilities
{
	inline constexpr const char* RESOURCE_TYPE_RECORD_PREFIX = "ResourceType";

	struct SCVars
	{
		SCVars()
			: verbosity(1)
			, bypassLocks(0)
		{
		}

		int32 verbosity;
		int32 bypassLocks;
	};

	struct SGlobalDebugVariables
	{
		static EResourceContainerDebugDrawMode g_drawMode;
		static CryStringT<char> g_nameFilter;
		static float g_distFilter;
	};

	void DebugShowInfo(IConsoleCmdArgs* pArgs);
	void DebugShowTarget(IConsoleCmdArgs* pArgs);
	void DebugFilterDistance(IConsoleCmdArgs* pArgs);
	void DebugFilterName(IConsoleCmdArgs* pArgs);

	void GetAllowedResources(
		const SResourceContainerParams& params,
		std::vector<CryGUID, TempAllocator<CryGUID>>& inclusiveOUT,
		std::vector<CryGUID, TempAllocator<CryGUID>>& exclusiveOUT);

	bool IsResourceAllowed(
		CryGUID resourceId,
		const eastl::span<CryGUID>& inclusiveResources,
		const eastl::span<CryGUID>& exclusiveResources);

	bool AreResourcesAllowed(const SResourceContainerParams& params, const TResourceValueMap& resources);
	bool AreResourcesAllowed(const SResourceContainerParams& params, const std::vector<CryGUID, TempAllocator<CryGUID>>& resources);
	void RemoveDisallowedResources(const SResourceContainerParams& params, VectorMap<CryGUID, float>& composition);

	void RegisterCvars();
	bool CheckIsClient(const char* sourceFunction = nullptr);
	bool CheckAuthority(IEntityPtr entityPtr, const char* sourceFunction = nullptr);
	CryStackStringT<char, 512> GetDebugDumpValueMap(const TResourceValueMap& values);

	void AddGroupResourcesRecursive(
		const DataCoreRecordRef<SResourceTypeGroup>& group,
		std::vector<CryGUID, TempAllocator<CryGUID>>& resourcesOUT);

	void AddGroupResourcesRecursive(
		const DataCoreRecordRef<SResourceTypeGroup>& group,
		std::vector<std::pair<CryStringT<char>, CryGUID>>& resourcesOUT);

	void GetResourceDatabaseList(std::vector<std::pair<CryStringT<char>, CryGUID>>& resourceList);
	DataCoreRecordRef<SResourceTypeDatabase> GetResourceTypeDatabase();

	TResourceValueTmpMap MapAfterRequest(
		const TResourceValueMap& currentValues,
		const TResourceValueMap& requestValues,
		EResourceContainerAction action);

	void GenerateValueMapFromDefaultComposition(
		const SResourceContainerInitArgs& resourceContainerInitArgs,
		TResourceValueMap& valueMap);

	TResourceValueMap GetValueMapAdjusted(
		const SResourceContainerInitArgs& resourceContainerInitArgs,
		const SResourceValueState& value);

	SResourceCrcState CrcStateFromResourceState(const SResourceValueState& value);
	SResourceValueState ValueStateFromCrcState(const SResourceCrcState& value);
	SResourceValueState ValueStateFromSnapshot(const SResourceContainerParams* pParams, std::shared_ptr<IEntitySnapshot> pSnapshot);
	IConsoleArgumentAutoComplete* GetResourceTypesAutoComplete();

	template <typename TMap>
	void ModifyMapClear(TMap& currentMap)
	{
		currentMap.Clear();
	}

	template <typename TMap>
	void ModifyMapClearSet(TMap& currentMap, const TMap& modificationRequestMap)
	{
		currentMap = modificationRequestMap;
	}

	template <typename TMap>
	void ModifyMapSet(TMap& currentMap, const TMap& modificationRequestMap)
	{
		for (const typename TMap::value_type& entry : modificationRequestMap)
		{
			currentMap.Set(entry.first, entry.second);
		}
	}

	template <typename TMap>
	void ModifyMapAdd(TMap& currentMap, const TMap& modificationRequestMap)
	{
		for (const typename TMap::value_type& entry : modificationRequestMap)
		{
			currentMap.Add(entry.first, entry.second);
		}
	}

	template <typename TMap>
	void ModifyMapByAction(TMap& currentMap, const TMap& modificationRequestMap, EResourceContainerAction action)
	{
		switch (action)
		{
		case EResourceContainerAction::Clear:
			ModifyMapClear(currentMap);
			break;
		case EResourceContainerAction::ClearAndSet:
			ModifyMapClearSet(currentMap, modificationRequestMap);
			break;
		case EResourceContainerAction::Set:
			ModifyMapSet(currentMap, modificationRequestMap);
			break;
		case EResourceContainerAction::Add:
			ModifyMapAdd(currentMap, modificationRequestMap);
			break;
		default:
			break;
		}
	}

	template <typename TMap>
	void ModifyValueStateByAction(SResourceValueState& currentValue, const TMap& modificationRequestMap, EResourceContainerAction action)
	{
		ModifyMapByAction(currentValue.WriteMap(), modificationRequestMap, action);
	}

	template <typename TMap>
	int64 GetValueMapOccupancy(const TMap& valueMap)
	{
		int64 totalOccupancy = 0;
		for (const typename TMap::value_type& entry : valueMap)
		{
			totalOccupancy += entry.second;
		}
		return totalOccupancy;
	}

	template <typename TMap>
	bool AllValuesPositive(const TMap& valueMap)
	{
		for (const typename TMap::value_type& entry : valueMap)
		{
			if (entry.second < 0)
			{
				return false;
			}
		}
		return true;
	}
}

extern ResourceContainerUtilities::SCVars g_resourceContainerDebug;
