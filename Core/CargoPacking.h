#pragma once

#include <ContainerPacking/ContainerPacking.h>
#include <CryCore/Containers/AccumulatingMap.h>
#include <CryCore/Containers/VectorMap.h>
#include <CryCore/Multithreading/CigCriticalSection.h>
#include <CryDataCore/DataCoreRecordRef.h>
#include <CryEntitySystem/IEntity.h>
#include <CryString/CryString.h>
#include <ICIGCargoSystem/CargoUnits.h>
#include <ICIGCargoSystem/ICargoSystem.h>
#include <IGameDll/IInventoryContainerManager.h>
#include <map>
#include <utility>
#include <vector>

struct IEntityClass;
struct IEntityClassRegistry;
struct SGridBox;
struct SGridCapacityAndOccupancy;
struct SInventoryContainerComponentParams;
struct SInventoryContainerDef;
struct SInventoryContainerGridItem;
struct SInventoryOpenContainerTypeDef;
struct SItemPortItemParams;

namespace CargoPacking
{
	enum EPackingPlanInitFlags : uint64
	{
		ePIF_None = 0,
		ePIF_GenerateFreeSpaces = 1ULL << 1
	};

	enum class EFreeSpaceInsertType : uint8
	{
		Item = 0,
		Occlusion = 1
	};

	enum EPackingUnitTestResult : uint64
	{
		ePTR_Success = 0,
		ePTR_TestsInitializationFailed = 1ULL << 0,
		ePTR_VehicleFullLoadTestFailed = 1ULL << 1,
		ePTR_MixedResourcesTestFailed = 1ULL << 2,
		ePTR_VehicleAllPartialLoadsTestFailed = 1ULL << 3,
		ePTR_AccumulatedLoadTestFailed = 1ULL << 4,
		ePTR_UnpackAndRepackTestFailed = 1ULL << 5,
		ePTR_OcclusionTestFailed = 1ULL << 6,
		ePTR_NonSCULoadTestFailed = 1ULL << 7,
		ePTR_Undefined = static_cast<uint64>(-1)
	};

	enum EResourcePackingFlags : int32
	{
		eRPF_None = 0,
		eRPF_ForceResourceMapGeneration = 1
	};

	enum EUnpackMarkedFlags : uint8
	{
		eUMF_Unpacked = 1 << 0,
		eUMF_Split = 1 << 1,
		eUMF_Repacked = 1 << 2,
		eUMF_UnpackedAndSplit = eUMF_Unpacked | eUMF_Split,
		eUMF_All = 255
	};

	enum EValidationFlags : uint64
	{
		VALIDATE_OCCUPANCY = 1ULL << 0,
		VALIDATE_FREESPACE_INTERSECTION = 1ULL << 1,
		VALIDATE_ENTRIES = 1ULL << 2,
		VALIDATE_RANKS = 1ULL << 3,
		OPTIONAL_VALIDATION_FLAGS = VALIDATE_RANKS,
		DEFAULT_VALIDATION = ~OPTIONAL_VALIDATION_FLAGS,
		ALL_VALIDATION = static_cast<uint64>(-1)
	};

	using TResourceValueMap = AccumulatingMap<SResourceWithQuality<CryGUID>, int64, true, VectorMap<SResourceWithQuality<CryGUID>, int64>>;
	using TEntityResourceMaps = std::map<EntityId, TResourceValueMap>;
	using TDeletionRequests = VectorMap<SInventoryId, std::vector<SDeleteItemRequestParams>>;

	struct SRepackUpdates
	{
		std::vector<SMoveItemRequest> moveItemRequests;
		std::vector<CryStringT<char>> itemRanks;
	};

	using TRepackContext = std::pair<EntityId, EntityId>;
	using TRepackRequests = std::map<TRepackContext, SRepackUpdates>;

	struct SCargoGridTestData
	{
		const IEntityClass* pCargoGridClass = nullptr;
		const SInventoryContainerComponentParams* pInventoryParams = nullptr;
		const SInventoryOpenContainerTypeDef* pOpenContainerParams = nullptr;
		const DataCoreRecordRef<SInventoryContainerDef> containerParamsRecord;
	};

	struct SVehicleTestData
	{
		const IEntityClass* pVehicleClass = nullptr;
		std::vector<SCargoGridTestData> cargoGridTestData;
		std::vector<SGridCapacityAndOccupancy> gridDataAndOccupancy;
	};

	struct SVehicleTestResult
	{
		const SVehicleTestData* pVehicleTestData = nullptr;
		double testDurationMS = 0.0;
		EPackingUnitTestResult testResult = ePTR_Undefined;
	};

	struct SVehicleTestResults
	{
		explicit SVehicleTestResults(const char* pTestName)
			: testName(pTestName)
		{
			longestSuccessfulTest.testDurationMS = 0.0;
			shortestSuccessfulTest.testDurationMS = DBL_MAX;
		}

		const char* testName = nullptr;
		uint64 averageSuccesfulTestDuration64 = 0;
		SVehicleTestResult longestSuccessfulTest;
		SVehicleTestResult shortestSuccessfulTest;
		std::vector<SVehicleTestResult> subPassResults;
		EPackingUnitTestResult overallTestResult = ePTR_Success;
		uint64 numTestsSucceeded = 0;
		uint64 numTestsFailed = 0;
	};

	struct SPackingUnitTestDriver
	{
		enum EUnitTestState : int32
		{
			eUTS_WaitingForRequest = 0,
			eUTS_TestsPending = 1,
			eUTS_ReadyToSubmitTestsJob = 2,
			eUTS_TestsJobSubmitted = 3,
			eUTS_TestsRunning = 4,
			eUTS_TestsComplete = 5,
			eUTS_ResultsLogged = 6
		};

		void Update();

		CIGCriticalSection m_criticalSection;
		EUnitTestState m_testState = eUTS_WaitingForRequest;
		EPackingUnitTestResult m_result = ePTR_Undefined;
		CryStringT<char> m_logText;
		CryStackStringT<char, 512> m_errorText;
	};

	bool ValidateCargoGrids(const std::vector<ContainerPacking::SContainer>& rCargoGrids, uint64 validationFlags = DEFAULT_VALIDATION);

	void CoalesceFreeSpacesInRange(std::vector<ContainerPacking::SFreeSpace>& rAvailableFreeSpaces, size_t startIndex, size_t boundaryIndex);
	void CoalesceFreeSpaces(std::vector<ContainerPacking::SFreeSpace>& rAvailableFreeSpaces);

	ECargoPackingResult GenerateFreeSpaces(ContainerPacking::SContainer& rContainer);
	ECargoPackingResult SegmentFreeSpaceByBlockInsert(ContainerPacking::SContainer& rContainer, SGridBox block, EFreeSpaceInsertType insertType, bool bBlockSupportsSelfStacking, const IEntityClass* pBlockSelfStackingClass);
	ECargoPackingResult MergeFreeSpacesByBlockExtract(ContainerPacking::SContainer& rContainer, SGridBox block, bool bBlockSupportsSelfStacking, const IEntityClass* pBlockSelfStackingClass);

	ECargoPackingResult InitializePackingPlanFromGridAndOccupancyVec(const EntityId parentEntityId, const IEntityClass* pParentClass, const std::vector<SGridCapacityAndOccupancy>& rGridData, ContainerPacking::SPackingPlan& rPackingPlan, EPackingPlanInitFlags initFlags = ePIF_GenerateFreeSpaces);

	ECargoPackingResult InitializePackingPlan(
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const EntityId containerEntityId,
		const IEntityClass* pContainerClass,
		const SInventoryOpenContainerTypeDef* pOpenContainerParams,
		const SCargoAmount occupancy,
		const std::vector<SInventoryContainerGridItem>& rGridItems,
		ContainerPacking::SPackingPlan& rPackingPlan);

	ECargoPackingResult GeneratePackedResourceRequests(
		const EntityId legalOwnerId,
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const std::vector<SGridCapacityAndOccupancy>& rGridData,
		const std::vector<ICargoSystem::SResourceQuantityEntry>& rAddedResources,
		EResourcePackingFlags optionalFlags,
		ContainerPacking::SPackingPlan& rPackingPlan);

	ECargoPackingResult GenerateUnpackedResourceRequests(
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const std::vector<SGridCapacityAndOccupancy>& rGridData,
		const TEntityResourceMaps& rEntityResourceMaps,
		std::vector<ICargoSystem::SSellingResourceQuantityEntry>&& rrRemovedResources,
		ContainerPacking::SUnpackingPlan& rUnpackingPlan);

	ECargoPackingResult GenerateCargoPackingPlan(std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>>& rPendingEntries, ContainerPacking::SPackingPlan& rPackingPlan);
	ECargoPackingResult GenerateCargoUnpackingPlan(ContainerPacking::SUnpackingPlan& rUnpackingPlan);

	void SortUnpackingPlanContainersItems(ContainerPacking::SUnpackingPlan& rUnpackingPlan);
	void Unpack_CollectDeletionRequests(const ContainerPacking::SUnpackingPlan& rUnpackingPlan, EUnpackMarkedFlags collectedFlags, TDeletionRequests& rDeletionRequests);
	void Unpack_CollectRepackMoveRequests(const ContainerPacking::SUnpackingPlan& rUnpackingPlan, TRepackRequests& rRepackRequests);

	inline void Unpack_CollectSplitResources(const ContainerPacking::SUnpackingPlan& rUnpackingPlan, std::vector<ICargoSystem::SSellingResourceQuantityEntry>& rSplitResources)
	{
		using ContainerPacking::SUnpackingPlan;
		for (const SUnpackingPlan::SUnpackedContainer& rUnpackedContainer : rUnpackingPlan.unpackedEntriesByContainer)
		{
			for (const ContainerPacking::SItem& rUnpackedEntry : rUnpackedContainer.unpackedEntries)
			{
				CRY_ASSERT(
					rUnpackedEntry.creationRequest.quantity == SUnpackingPlan::kMarkedUnpacked ||
					rUnpackedEntry.creationRequest.quantity == SUnpackingPlan::kMarkedSplit ||
					rUnpackedEntry.creationRequest.quantity == SUnpackingPlan::kMarkedRepacked);
				if (rUnpackedEntry.creationRequest.quantity != ContainerPacking::SUnpackingPlan::kMarkedSplit)
				{
					continue;
				}

				CRY_ASSERT(rUnpackedEntry.resourceValueMap.size() == 1);
				for (const std::pair<SResourceWithQuality<CryGUID>, int64>& rResourceValue : rUnpackedEntry.resourceValueMap)
				{
					const CryGUID resourceGUID = rResourceValue.first.m_resource;
					const SCargoAmount splitAmount(SMicroCargoUnit(rResourceValue.second));
					std::vector<ICargoSystem::SSellingResourceQuantityEntry>::iterator it = std::find_if(
						rSplitResources.begin(),
						rSplitResources.end(),
						[&resourceGUID](const ICargoSystem::SSellingResourceQuantityEntry& rEntry)
						{
							return rEntry.resourceClassGUID == resourceGUID;
						});

					if (it != rSplitResources.end())
					{
						it->quantity += splitAmount;
					}
					else
					{
						ICargoSystem::SSellingResourceQuantityEntry newEntry;
						newEntry.resourceClassGUID = resourceGUID;
						newEntry.legalOwnerId = rUnpackedEntry.creationRequest.ownerId;
						newEntry.quantity = splitAmount;
						rSplitResources.emplace_back(std::move(newEntry));
					}
				}
			}
		}
	}

	ECargoPackingResult CreateCargoGridEntry(
		const EntityId parentEntityId,
		const char* parentClassName,
		const EntityId containerId,
		const IEntityClass* pGridClass,
		const SInventoryContainerComponentParams* pInventoryContainerParams,
		SCargoAmount occupancyEffective,
		SCargoAmount capacity,
		size_t numExistingEntries,
		const std::vector<SGridBox>& rOcclusions,
		ContainerPacking::SPackingPlan& rPackingPlan);

	ECargoPackingResult CacheAndCreateContainerEntry(
		const IEntityClassRegistry* pClassRegistry,
		const EntityId parentEntityId,
		const char* parentClassName,
		const EntityId entryEntityId,
		const CryGUID& rEntryClassGUID,
		const EntityId legalOwnerId,
		Vec3_tpl<uint64> itemDimensions,
		const CryStringT<char>& rEntryRank,
		ContainerPacking::SContainer& rContainer,
		std::vector<std::pair<CryGUID, ContainerPacking::SItem>, TempAllocator<std::pair<CryGUID, ContainerPacking::SItem>>>& rCachedEntries);

	ECargoPackingResult AddItemToPackingPlan(const SInventoryContainerGridItem& rGridItem, const IEntityPtr pContainerEntity, ContainerPacking::SPackingPlan& rPackingPlan);
	ECargoPackingResult RemoveItemFromPackingFromPlan(const EntityId itemGEID, const IEntityPtr pContainerEntity, ContainerPacking::SPackingPlan& rPackingPlan);

	EPackingUnitTestResult RunPackingUnitTests(CryStringT<char>& rLogText, CryStackStringT<char, 512>& rErrorText);
}

class CContainerPacking : public IContainerPacking
{
public:
	virtual ECargoPackingResult GeneratePackingPlan(std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>>& rPendingEntries, ContainerPacking::SPackingPlan& rPackingPlan) const override;
	virtual ECargoPackingResult InitializePackingPlan(const EntityId parentEntityId, const IEntityClass* pParentClass, const std::vector<SGridCapacityAndOccupancy>& rGridData, ContainerPacking::SPackingPlan& rPackingPlan) const override;
	virtual ECargoPackingResult InitializePackingPlan(
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const EntityId containerEntityId,
		const IEntityClass* pContainerClass,
		const SInventoryOpenContainerTypeDef* pOpenContainerParams,
		const SCargoAmount occupancy,
		const std::vector<SInventoryContainerGridItem>& rGridItems,
		ContainerPacking::SPackingPlan& rPackingPlan) const override;
	virtual ECargoPackingResult GenerateCargoUnpackingPlan(ContainerPacking::SUnpackingPlan& rUnpackingPlan) const override;
	virtual ECargoPackingResult InitializeUnpackingPlan(const ContainerPacking::SPackingPlan& rPackingPlan, ContainerPacking::SUnpackingPlan& rUnpackingPlan) const override;
	virtual ECargoPackingResult AddItemToPackingPlan(const SInventoryContainerGridItem& rGridItem, const IEntityPtr pContainerEntity, ContainerPacking::SPackingPlan& rPackingPlan) const override;
	virtual ECargoPackingResult RemoveItemFromPackingFromPlan(const EntityId itemGEID, const IEntityPtr pContainerEntity, ContainerPacking::SPackingPlan& rPackingPlan) const override;
};
