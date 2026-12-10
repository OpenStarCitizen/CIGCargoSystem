#include "pch.h"
#include <ICIGCargoSystem/ResourceContainerUtilities.h>

#include <CryCore/Assert/CryAssert.h>
#include <CryCore/Containers/StlUtils.h>
#include <CryCore/Math/MTRand.h>
#include <CryCore/Profiling/CigProfile.h>
#include <CryCore/Tracing/CigTrace.h>
#include <CryDataCore/IDataCore.h>
#include <CrySystem/ISystem.h>
#include <Crafting/MaterialQualityGeneration.h>
#include <ICIGCargoSystem/ICargoSystem.h>
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <string>

static const char* RESOURCE_CONTAINER_SHOW_INFO = "g_resourceContainer.showInfo";
static const char* RESOURCE_CONTAINER_SHOW_INFO_HELPSTRING = "Show info for spawned resource containers. To hide the info again use 'g_resourceContainer.showInfo 0'";
static const char* RESOURCE_CONTAINER_SHOW_TARGET = "g_resourceContainer.showTarget";
static const char* RESOURCE_CONTAINER_SHOW_TARGET_HELPSTRING = "Show which resource container(s) are targeted. To hide the info again use 'g_resourceContainer.showTarget 0'";
static const char* RESOURCE_CONTAINER_FILTER_INFO_DIST = "g_resourceContainer.filterInfo.dist";
static const char* RESOURCE_CONTAINER_FILTER_INFO_DIST_HELPSTRING = "Filter info by distance. Usage: g_resourceContainer.filterInfo.dist <distance>";
static const char* RESOURCE_CONTAINER_FILTER_INFO_NAME = "g_resourceContainer.filterInfo.name";
static const char* RESOURCE_CONTAINER_FILTER_INFO_NAME_HELPSTRING = "Filter info by record name. Usage: g_resourceContainer.filterInfo.name <substring>";
static const char* RESOURCE_CONTAINER_VERBOSITY_HELPSTRING = "Set debug verbosity level.";
static const char* RESOURCE_CONTAINER_BYPASS_LOCKS_HELPSTRING = "Disregard the result of lock services in order to continue logic.";

ResourceContainerUtilities::SCVars g_resourceContainerDebug;
CFreeFormVariable<SResourceCrcState> g_resourceContainerFreeFormMap(kResourceContainerValueMapName, SResourceCrcState());

EResourceContainerDebugDrawMode ResourceContainerUtilities::SGlobalDebugVariables::g_drawMode = EResourceContainerDebugDrawMode::none;
CryStringT<char> ResourceContainerUtilities::SGlobalDebugVariables::g_nameFilter;
float ResourceContainerUtilities::SGlobalDebugVariables::g_distFilter = 0.0f;

static SResourceTypesAutoComplete g_ResourceTypesAutoComplete;

void ResourceContainerUtilities::DebugShowInfo(IConsoleCmdArgs* pArgs)
{
	if (!CheckIsClient("ResourceContainerUtilities::DebugShowInfo"))
	{
		return;
	}

	EResourceContainerDebugDrawMode newMode = EResourceContainerDebugDrawMode::info;
	if (pArgs->GetArgCount() == 2)
	{
		std::string argStr(pArgs->GetArg(1));
		int32 value = std::stoi(argStr);
		if (value == 0)
		{
			newMode = EResourceContainerDebugDrawMode::none;
		}
	}

	SGlobalDebugVariables::g_drawMode = newMode;
}

void ResourceContainerUtilities::DebugShowTarget(IConsoleCmdArgs* pArgs)
{
	if (!CheckIsClient("ResourceContainerUtilities::DebugShowTarget"))
	{
		return;
	}

	EResourceContainerDebugDrawMode newMode = EResourceContainerDebugDrawMode::target;
	if (pArgs->GetArgCount() == 2)
	{
		std::string argStr(pArgs->GetArg(1));
		int32 value = std::stoi(argStr);
		if (value == 0)
		{
			newMode = EResourceContainerDebugDrawMode::none;
		}
	}

	SGlobalDebugVariables::g_drawMode = newMode;
}

void ResourceContainerUtilities::DebugFilterDistance(IConsoleCmdArgs* pArgs)
{
	if (!CheckIsClient("ResourceContainerUtilities::DebugFilterDistance"))
	{
		return;
	}

	double dist = std::numeric_limits<double>::max();
	if (pArgs->GetArgCount() == 2)
	{
		dist = std::atof(pArgs->GetArg(1));
	}
	else if (pArgs->GetArgCount() > 2)
	{
		if (g_resourceContainerDebug.verbosity >= 2)
		{
			CIG_TRACE_INFO({ ETraceTag::Resource }, "[$$] invalid params. Check usage with ?", pArgs->GetArg(0));
		}
		return;
	}

	SGlobalDebugVariables::g_drawMode = EResourceContainerDebugDrawMode::info;
	SGlobalDebugVariables::g_distFilter = static_cast<float>(dist);
}

void ResourceContainerUtilities::DebugFilterName(IConsoleCmdArgs* pArgs)
{
	if (!CheckIsClient("ResourceContainerUtilities::DebugFilterName"))
	{
		return;
	}

	CryStringT<char> filterString;
	if (pArgs->GetArgCount() == 2)
	{
		filterString = pArgs->GetArg(1);
		return;
	}
	else if (pArgs->GetArgCount() > 2)
	{
		if (g_resourceContainerDebug.verbosity >= 2)
		{
			CIG_TRACE_INFO({ ETraceTag::Resource }, "[$$] invalid params. Check usage with ?", pArgs->GetArg(0));
		}
		return;
	}

	SGlobalDebugVariables::g_drawMode = EResourceContainerDebugDrawMode::info;
	SGlobalDebugVariables::g_nameFilter = filterString;
}

SResourceCrcState::SResourceCrcState(const TResourceValueMap& other, SResourceValueState::EVersion initVersion)
	: version(static_cast<uint32>(initVersion))
{
	for (const std::pair<SResourceWithQuality<CryGUID>, int64>& entry : other)
	{
		uint32 resourceCrc = entry.first.GetResource().ComputeCRC();
		SResourceWithQuality<uint32> crcInstance(resourceCrc, entry.first.GetQuality());
		crcMap[crcInstance] = entry.second;
	}
}

SResourceCrcState::SResourceCrcState(const TResourceValueMap& other, const uint32 _version)
	: version(_version)
{
	for (const std::pair<SResourceWithQuality<CryGUID>, int64>& entry : other)
	{
		uint32 resourceCrc = entry.first.GetResource().ComputeCRC();
		SResourceWithQuality<uint32> crcInstance(resourceCrc, entry.first.GetQuality());
		crcMap[crcInstance] = entry.second;
	}
}

void ResourceContainerUtilities::GetAllowedResources(
	const SResourceContainerParams& params,
	std::vector<CryGUID, TempAllocator<CryGUID>>& inclusiveOUT,
	std::vector<CryGUID, TempAllocator<CryGUID>>& exclusiveOUT)
{
	CIG_PROFILE_FUNCTION(PROFILE_GAME_ITEM_RESOURCE);
	inclusiveOUT.clear();
	exclusiveOUT.clear();

	for (const DataCoreRecordRef<SResourceTypeGroup>& rg : params.inclusiveGroups)
	{
		if (!rg)
		{
			if (g_resourceContainerDebug.verbosity >= 2)
			{
				CIG_TRACE_INFO({ ETraceTag::Resource }, "[$$] Invalid inclusive SResourceTypeGroup record. Check DataForge for errors. [$$]", "ResourceContainerUtilities::GetAllowedResources", params.GetTypeName());
			}
			return;
		}
		AddGroupResourcesRecursive(rg, inclusiveOUT);
	}

	for (const DataCoreRecordRef<SResourceType>& rt : params.inclusiveResources)
	{
		if (!rt)
		{
			if (g_resourceContainerDebug.verbosity >= 2)
			{
				CIG_TRACE_INFO({ ETraceTag::Resource }, "[$$] Invalid SResourceType record. Check DataForge for errors. [$$]", "ResourceContainerUtilities::GetAllowedResources", params.GetTypeName());
			}
			return;
		}
		stl::push_back_unique(inclusiveOUT, rt.GetGUID());
	}

	for (const DataCoreRecordRef<SResourceTypeGroup>& rg : params.exclusiveGroups)
	{
		if (!rg)
		{
			if (g_resourceContainerDebug.verbosity >= 2)
			{
				CIG_TRACE_INFO({ ETraceTag::Resource }, "[$$] Invalid exclusive SResourceTypeGroup record. Check DataForge for errors. [$$]", "ResourceContainerUtilities::GetAllowedResources", params.GetTypeName());
			}
			return;
		}
		AddGroupResourcesRecursive(rg, exclusiveOUT);
	}

	for (const DataCoreRecordRef<SResourceType>& rt : params.exclusiveResources)
	{
		if (!rt)
		{
			if (g_resourceContainerDebug.verbosity >= 2)
			{
				CIG_TRACE_INFO({ ETraceTag::Resource }, "[$$] Invalid SResourceType record. Check DataForge for errors. [$$]", "ResourceContainerUtilities::GetAllowedResources", params.GetTypeName());
			}
			return;
		}
		exclusiveOUT.emplace_back(rt.GetGUID());
	}
}

bool ResourceContainerUtilities::IsResourceAllowed(
	CryGUID resourceId,
	const eastl::span<CryGUID>& inclusiveResources,
	const eastl::span<CryGUID>& exclusiveResources)
{
	CryGUID* inIt = std::find_if(inclusiveResources.begin(), inclusiveResources.end(), [&resourceId](const CryGUID& c)
	{
		return c == resourceId;
	});

	CryGUID* exIt = std::find_if(exclusiveResources.begin(), exclusiveResources.end(), [&resourceId](const CryGUID& c)
	{
		return c == resourceId;
	});

	return (inIt != inclusiveResources.end() || inclusiveResources.empty()) && (exIt == exclusiveResources.end());
}

bool ResourceContainerUtilities::AreResourcesAllowed(const SResourceContainerParams& params, const TResourceValueMap& resources)
{
	std::vector<CryGUID, TempAllocator<CryGUID>> resourceGUIDs;
	resourceGUIDs.reserve(resources.size());

	for (const std::pair<SResourceWithQuality<CryGUID>, int64>& vp : resources)
	{
		if (resourceGUIDs.empty() || resourceGUIDs.back() != vp.first.GetResource())
		{
			resourceGUIDs.emplace_back(vp.first.GetResource());
		}
	}

	return AreResourcesAllowed(params, resourceGUIDs);
}

bool ResourceContainerUtilities::AreResourcesAllowed(const SResourceContainerParams& params, const std::vector<CryGUID, TempAllocator<CryGUID>>& resources)
{
	std::vector<CryGUID, TempAllocator<CryGUID>> inclusive;
	std::vector<CryGUID, TempAllocator<CryGUID>> exclusive;
	GetAllowedResources(params, inclusive, exclusive);

	if (!inclusive.empty() || !exclusive.empty())
	{
		for (const CryGUID& resourceId : resources)
		{
			eastl::span<CryGUID> inclusiveSpan(inclusive);
			eastl::span<CryGUID> exclusiveSpan(exclusive);
			if (!IsResourceAllowed(resourceId, inclusiveSpan, exclusiveSpan))
			{
				return false;
			}
		}
	}

	return true;
}

void ResourceContainerUtilities::RemoveDisallowedResources(const SResourceContainerParams& params, VectorMap<CryGUID, float>& composition)
{
	std::vector<CryGUID, TempAllocator<CryGUID>> inclusive;
	std::vector<CryGUID, TempAllocator<CryGUID>> exclusive;
	GetAllowedResources(params, inclusive, exclusive);

	if (inclusive.empty() && exclusive.empty())
	{
		return;
	}

	VectorMap<CryGUID, float>::iterator it = composition.begin();
	while (it != composition.end())
	{
		CryGUID id = it->first;
		std::vector<CryGUID, TempAllocator<CryGUID>>::iterator inIt = std::find_if(inclusive.begin(), inclusive.end(), [&id](const CryGUID& c)
		{
			return c == id;
		});

		std::vector<CryGUID, TempAllocator<CryGUID>>::iterator exIt = std::find_if(exclusive.begin(), exclusive.end(), [&id](const CryGUID& c)
		{
			return c == id;
		});

		if ((inIt != inclusive.end() || inclusive.empty()) && exIt == exclusive.end())
		{
			++it;
		}
		else
		{
			it = composition.erase(it);
		}
	}
}

void ResourceContainerUtilities::RegisterCvars()
{
	REGISTER_COMMAND(RESOURCE_CONTAINER_SHOW_INFO, ResourceContainerUtilities::DebugShowInfo, VF_DEV_ONLY, RESOURCE_CONTAINER_SHOW_INFO_HELPSTRING);
	REGISTER_COMMAND(RESOURCE_CONTAINER_SHOW_TARGET, ResourceContainerUtilities::DebugShowTarget, VF_DEV_ONLY, RESOURCE_CONTAINER_SHOW_TARGET_HELPSTRING);
	REGISTER_COMMAND(RESOURCE_CONTAINER_FILTER_INFO_DIST, ResourceContainerUtilities::DebugFilterDistance, VF_DEV_ONLY, RESOURCE_CONTAINER_FILTER_INFO_DIST_HELPSTRING);
	REGISTER_COMMAND(RESOURCE_CONTAINER_FILTER_INFO_NAME, ResourceContainerUtilities::DebugFilterName, VF_DEV_ONLY, RESOURCE_CONTAINER_FILTER_INFO_NAME_HELPSTRING);
	REGISTER_CVAR2("g_resourceContainerDebug.verbosity", &g_resourceContainerDebug.verbosity, 1, VF_DEV_ONLY | VF_NET_SYNCED, RESOURCE_CONTAINER_VERBOSITY_HELPSTRING);
	REGISTER_CVAR2("g_resourceContainerDebug.bypassLocks", &g_resourceContainerDebug.bypassLocks, 0, VF_DEV_ONLY | VF_NET_SYNCED, RESOURCE_CONTAINER_BYPASS_LOCKS_HELPSTRING);
}

bool ResourceContainerUtilities::CheckIsClient(const char* sourceFunction)
{
	if (gEnv->bClient)
	{
		return true;
	}

	if (g_resourceContainerDebug.verbosity >= 1)
	{
		CIG_TRACE_ERROR({ ETraceTag::Resource }, "Tried to execute a Client only function from [$$]!", cigTraceFld_text<cigTraceFldDef_Function>(sourceFunction != nullptr ? sourceFunction : "unknown"));
	}

	return false;
}

bool ResourceContainerUtilities::CheckAuthority(IEntityPtr entityPtr, const char* sourceFunction)
{
	if (!entityPtr)
	{
		return false;
	}

	if (entityPtr->HasAuthority())
	{
		return true;
	}

	if (g_resourceContainerDebug.verbosity >= 1)
	{
		CIG_TRACE_ERROR(
			{ ETraceTag::Resource },
			"Entity [$$] named [$$] Tried to execute on [$$] without Authority from [$$].",
			cigTraceFld_entityId<cigTraceFldDef_EntityId>(entityPtr->GetId()),
			cigTraceFld_text<cigTraceFldDef_Name>(entityPtr->GetName()),
			cigTraceFld_text<cigTraceFldDef_Text>(gEnv->bServer ? CryStringT<char>("non-authoratative server") : CryStringT<char>("client")),
			cigTraceFld_text<cigTraceFldDef_Function>(sourceFunction != nullptr ? sourceFunction : "unknown"));
	}

	return false;
}

CryStackStringT<char, 512> ResourceContainerUtilities::GetDebugDumpValueMap(const TResourceValueMap& values)
{
	CryStackStringT<char, 512> result;

	for (const std::pair<SResourceWithQuality<CryGUID>, int64>& p : values)
	{
		DataCoreRecordRef<SResourceType> rec(p.first.GetResource());
		CryStackStringT<char, 512> str;
		str.Format("%s Q%d : %lli\n", rec ? rec.GetName().c_str() : "(Unknown)", p.first.GetQuality().GetRaw(), p.second);
		result.append(str);
	}

	return result;
}

void ResourceContainerUtilities::AddGroupResourcesRecursive(
	const DataCoreRecordRef<SResourceTypeGroup>& group,
	std::vector<CryGUID, TempAllocator<CryGUID>>& resourcesOUT)
{
	if (!group)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR({ ETraceTag::Resource }, "[$$] Missing SResourceTypeGroup record. Check DataForge for errors.", "ResourceContainerUtilities::AddGroupResourcesRecursive");
		}
		return;
	}

	for (const DataCoreRecordRef<SResourceType>& rt : (*group).resources)
	{
		resourcesOUT.emplace_back(rt.GetGUID());
	}

	for (const DataCoreRecordRef<SResourceTypeGroup>& rg : (*group).groups)
	{
		AddGroupResourcesRecursive(rg, resourcesOUT);
	}
}

void ResourceContainerUtilities::AddGroupResourcesRecursive(
	const DataCoreRecordRef<SResourceTypeGroup>& group,
	std::vector<std::pair<CryStringT<char>, CryGUID>>& resourcesOUT)
{
	if (!group)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR({ ETraceTag::Resource }, "[$$] Missing SResourceTypeGroup record. Check DataForge for errors.", "ResourceContainerUtilities::AddGroupResourcesRecursive");
		}
		return;
	}

	for (const DataCoreRecordRef<SResourceType>& rt : (*group).resources)
	{
		resourcesOUT.push_back(std::pair<CryStringT<char>, CryGUID>(rt.GetShortName(), rt.GetGUID()));
	}

	for (const DataCoreRecordRef<SResourceTypeGroup>& rg : (*group).groups)
	{
		AddGroupResourcesRecursive(rg, resourcesOUT);
	}
}

void ResourceContainerUtilities::GetResourceDatabaseList(std::vector<std::pair<CryStringT<char>, CryGUID>>& resourceList)
{
	DataCoreRecordRef<SResourceTypeDatabase> resourceTypeDatabase = GetResourceTypeDatabase();
	if (resourceTypeDatabase)
	{
		for (const DataCoreRecordRef<SResourceTypeGroup>& group : (*resourceTypeDatabase).groups)
		{
			AddGroupResourcesRecursive(group, resourceList);
		}
	}
}

DataCoreRecordRef<SResourceTypeDatabase> ResourceContainerUtilities::GetResourceTypeDatabase()
{
	std::vector<CryStringT<char>, TempAllocator<CryStringT<char>>> records;
	gEnv->pDataCore->GetRecordNamesForSchema("ResourceTypeDatabase", records);

	if (records.empty())
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR({ ETraceTag::Resource }, "[$$] No Resource Type Database found, expected one", "GetResourceDatabaseList");
		}
		return DataCoreRecordRef<SResourceTypeDatabase>();
	}

	if (records.size() != 1)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"Multiple Resource Type Databases found, expected one, found [$$]. Using [$$]",
				static_cast<uint32>(records.size()),
				records[0].c_str());
		}
	}

	const char* rtdbRecordName = records[0].c_str();
	DataCoreRecordRef<SResourceTypeDatabase> resourceTypeDatabase = gEnv->pDataCore->GetRecord<SResourceTypeDatabase>(rtdbRecordName);
	if (!resourceTypeDatabase)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR({ ETraceTag::Resource }, "Failed to find resource type database params for record name %s", rtdbRecordName);
		}
	}

	return resourceTypeDatabase;
}

TResourceValueTmpMap ResourceContainerUtilities::MapAfterRequest(
	const TResourceValueMap& currentValues,
	const TResourceValueMap& requestValues,
	EResourceContainerAction action)
{
	TResourceValueTmpMap result;
	result.GetContainer().insert(currentValues.begin(), currentValues.end());

	TResourceValueTmpMap requestMap;
	requestMap.GetContainer().insert(requestValues.begin(), requestValues.end());

	ModifyMapByAction(result, requestMap, action);
	return result;
}

void ResourceContainerUtilities::GenerateValueMapFromDefaultComposition(
	const SResourceContainerInitArgs& resourceContainerInitArgs,
	TResourceValueMap& valueMap)
{
	const SResourceContainerParams* pResourceContainerParams = resourceContainerInitArgs.pResourceContainerParams;
	CRY_ASSERT(pResourceContainerParams != nullptr);

	const float fillFactor = (pResourceContainerParams->GetMutabilityLevel() != EResourceContainerMutabilityLevel::Static)
		? pResourceContainerParams->defaultCompositionFillFactor
		: 1.0f;

	const int64 capacityToFill = static_cast<int64>(static_cast<float>(pResourceContainerParams->capacity->ConvertToResourceValue()) * fillFactor);

	float totalWeight = 0.0f;
	for (const SResourceContainerDefaultCompositionEntry& rEntry : pResourceContainerParams->defaultComposition)
	{
		totalWeight += rEntry.weight;
	}

	const size_t defaultCompositionSize = pResourceContainerParams->defaultComposition.size();
	std::vector<Crafting::SMaterialQuality, TempAllocator<Crafting::SMaterialQuality>> qualities(defaultCompositionSize, Crafting::ZERO_QUALITY);

	if (resourceContainerInitArgs.generateRandomQuality && pResourceContainerParams->generateRandomQuality)
	{
		const uint64 seed = resourceContainerInitArgs.entityId.GetValue();
		CMTRand_int32 rndGen(static_cast<uint32>(seed));
		for (size_t i = 0; i < defaultCompositionSize; ++i)
		{
			const SResourceContainerDefaultCompositionEntry& rEntry = pResourceContainerParams->defaultComposition[i];
			qualities[i] = Crafting::GenerateMaterialQuality(*rEntry.entry, resourceContainerInitArgs.locationIds, rndGen, 1.0f);
		}
	}

	int64 accumulatedOccupancy = 0;
	for (size_t i = 0; i < defaultCompositionSize; ++i)
	{
		const SResourceContainerDefaultCompositionEntry& rEntry = pResourceContainerParams->defaultComposition[i];
		const int64 rawOccupancy = static_cast<int64>((rEntry.weight / totalWeight) * static_cast<float>(capacityToFill));
		const int64 remainingCapacity = capacityToFill - accumulatedOccupancy;
		const int64 occupancy = (remainingCapacity < rawOccupancy) ? remainingCapacity : rawOccupancy;

		SResourceWithQuality<CryGUID> key(rEntry.entry.GetGUID(), qualities[i]);
		valueMap.Add(key, occupancy);
		accumulatedOccupancy += occupancy;
	}

	const int64 remainder = capacityToFill - accumulatedOccupancy;
	CRY_ASSERT_MESSAGE(remainder >= 0, "%s - Error with Default composition logic, remainder was < 0, tihs means our calculations overflow", "ResourceContainerUtilities::GenerateValueMapFromDefaultComposition");

	if (!valueMap.empty())
	{
		valueMap.GetContainer().rbegin()->second += remainder;
	}
}

TResourceValueMap ResourceContainerUtilities::GetValueMapAdjusted(
	const SResourceContainerInitArgs& resourceContainerInitArgs,
	const SResourceValueState& value)
{
	if (value.IsInitialized())
	{
		return value.ReadMap();
	}

	TResourceValueMap rValueMap;
	rValueMap.GetContainer().reserve(resourceContainerInitArgs.pResourceContainerParams->defaultComposition.size());
	GenerateValueMapFromDefaultComposition(resourceContainerInitArgs, rValueMap);
	return rValueMap;
}

SResourceCrcState ResourceContainerUtilities::CrcStateFromResourceState(const SResourceValueState& value)
{
	return SResourceCrcState(value.ReadMap(), value.GetVersion());
}

SResourceValueState ResourceContainerUtilities::ValueStateFromCrcState(const SResourceCrcState& value)
{
	return SResourceValueState(value.crcMap, value.version);
}

SResourceValueState::SResourceValueState(const TResourceCrcMap& other, const uint32 _version)
	: version(_version)
{
	for (const std::pair<SResourceWithQuality<uint32>, int64>& p : other)
	{
		const CryGUID resourceGuid = gEnv->pCargoSystem->FindResource(p.first.GetResource());
		SResourceWithQuality<CryGUID> resourceInstance(resourceGuid, p.first.GetQuality());
		map.Set(resourceInstance, p.second);
	}
}

TResourceValueMap& SResourceValueState::WriteMap()
{
	++version;
	return map;
}

bool SResourceValueState::IsInitialized() const
{
	return version != kUninitialized;
}

uint32 SResourceValueState::GetVersion() const
{
	return version;
}

void SResourceValueState::IncrementVersion()
{
	++version;
}

void SResourceValueState::AdjustValueMap(const SResourceContainerInitArgs& resourceContainerInitArgs)
{
	map = ResourceContainerUtilities::GetValueMapAdjusted(resourceContainerInitArgs, *this);
}

int SResourceTypesAutoComplete::GetCount(int argumentIndex, const CryStringT<char>& previousCommandLine) const
{
	if (m_resources.empty())
	{
		ResourceContainerUtilities::GetResourceDatabaseList(m_resources);
	}
	return static_cast<int>(m_resources.size());
}

const char* SResourceTypesAutoComplete::GetValue(int index, int argumentIndex, const CryStringT<char>& previousCommandLine) const
{
	return m_resources[index].first.c_str();
}

IConsoleArgumentAutoComplete* ResourceContainerUtilities::GetResourceTypesAutoComplete()
{
	return &g_ResourceTypesAutoComplete;
}

SResourceValueState ResourceContainerUtilities::ValueStateFromSnapshot(const SResourceContainerParams* pParams, std::shared_ptr<IEntitySnapshot> pSnapshot)
{
	SResourceCrcState crcMap;
	pSnapshot->Get(RC_SERIALIZED_MAP_NAME, crcMap);

	SResourceValueState result = ValueStateFromCrcState(crcMap);
	SResourceContainerInitArgs resourceContainerInitArgs(pParams, INVALID_ENTITYID, eastl::span<const uint32>(), false);
	result.AdjustValueMap(resourceContainerInitArgs);
	return result;
}
