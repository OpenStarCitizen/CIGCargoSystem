#include "pch.h"
#include "Core/CargoPacking.h"

#include "Core/CargoSystem.h"
#include <ICIGCargoSystem/ICIGCargoSystemCVars.h>
#include <ContainerPacking/ContainerPacking.h>
#include <ContainerPacking/ContainerPackingTypes.h>
#include <ContainerPacking/GridSquareTree.h>
#include <CryCore/Containers/CigTemporaryFunction.h>
#include <CryCore/Math/MTRand.h>
#include <CryCore/Profiling/CigProfile.h>
#include <CryCore/Tracing/CigTrace.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/IEntityClass.h>
#include <CryEntitySystem/IEntityComponentSystem.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CryGame/IGame.h>
#include <CryJobs/IJobManager.h>
#include <CrySystem/ILog.h>
#include <CrySystem/ISystem.h>
#include <EASTL/sort.h>
#include <EntityComponents/IEntityComponentATCSpawnable.h>
#include <EntityComponents/IEntityComponentDefaultLoadout.h>
#include <EntityComponents/IEntityPhysicsController.h>
#include <ICIGCargoSystem/CargoSystemUtilities.h>
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>
#include <ICIGCargoSystem/ResourceContainerUtilities.h>
#include <IGameDll/IAttachableComponent.h>
#include <IGameDll/IInventoryContainerComponent.h>
#include <IGameDll/IItemSystem.h>
#include <IGameDll/IShopManager.h>
#include <IGameDll/IVehicleSystem.h>
#include <IGameDll/InventoryUtils.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

namespace CargoPacking
{
	using namespace ContainerPacking;
	static constexpr uint64 kMaxContainerGridDimensionQCU = 2642245ULL;
	static constexpr int64 kMaxContainerGridDimensionMeters = 26422LL;
	static constexpr SMicroCargoUnit kMaxContainerGridVolumeSCU(132112250000LL);
	static const IEntityClass* const kInvalidSelfStackClass = reinterpret_cast<const IEntityClass*>(static_cast<uintptr_t>(1));

	static const SGridBox s_gridBoxBySCUSize[static_cast<size_t>(ContainerPacking::EBoxSCUSize::NumBoxSCUSizes)] =
	{
		SGridBox(),
		SGridBox::FromSize(ContainerPacking::s_boxQCUSizes[static_cast<size_t>(ContainerPacking::EBoxSCUSize::OneSCU)]),
		SGridBox::FromSize(ContainerPacking::s_boxQCUSizes[static_cast<size_t>(ContainerPacking::EBoxSCUSize::TwoSCU)]),
		SGridBox::FromSize(ContainerPacking::s_boxQCUSizes[static_cast<size_t>(ContainerPacking::EBoxSCUSize::FourSCU)]),
		SGridBox::FromSize(ContainerPacking::s_boxQCUSizes[static_cast<size_t>(ContainerPacking::EBoxSCUSize::EightSCU)]),
		SGridBox::FromSize(ContainerPacking::s_boxQCUSizes[static_cast<size_t>(ContainerPacking::EBoxSCUSize::SixteenSCU)]),
		SGridBox::FromSize(ContainerPacking::s_boxQCUSizes[static_cast<size_t>(ContainerPacking::EBoxSCUSize::TwentyFourSCU)]),
		SGridBox::FromSize(ContainerPacking::s_boxQCUSizes[static_cast<size_t>(ContainerPacking::EBoxSCUSize::ThirtyTwoSCU)])
	};

	static void CargoGrid_AddFreeSpace(ContainerPacking::SContainer& rContainer, const ContainerPacking::SFreeSpace& rFreeSpace)
	{
		CRY_ASSERT(rFreeSpace.gridBox.max.z + 1 == rContainer.size.z);
		CRY_ASSERT(rContainer.erasedFreeSpace >= rFreeSpace.gridBox.GetVolume());
		rContainer.erasedFreeSpace -= rFreeSpace.gridBox.GetVolume();
		CRY_ASSERT(rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace <= rContainer.capacityVolumeQCU.qcu);
		rContainer.availableFreeSpaces.emplace_back(rFreeSpace);
	}

	static std::vector<ContainerPacking::SFreeSpace>::iterator CargoGrid_OccupyFreeSpace(
		ContainerPacking::SContainer& rContainer,
		std::vector<ContainerPacking::SFreeSpace>::iterator freeSpaceIt,
		uint64 blockVolumeQCU)
	{
		CRY_ASSERT(freeSpaceIt != rContainer.availableFreeSpaces.end());
		CRY_ASSERT(rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace <= rContainer.capacityVolumeQCU.qcu);
		rContainer.erasedFreeSpace += freeSpaceIt->gridBox.GetVolume() - blockVolumeQCU;
		return rContainer.availableFreeSpaces.erase(freeSpaceIt);
	}

	static void CargoGrid_VacateFreeSpace(ContainerPacking::SContainer& rContainer, const ContainerPacking::SFreeSpace& rFreeSpace)
	{
		CRY_ASSERT(rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace <= rContainer.capacityVolumeQCU.qcu);
		rContainer.availableFreeSpaces.emplace_back(rFreeSpace);
	}

	static void CargoGrid_ShrinkAndUpdateFreeSpace(
		ContainerPacking::SContainer& rContainer,
		std::vector<ContainerPacking::SFreeSpace>::iterator freeSpaceIt,
		const ContainerPacking::SFreeSpace& rUpdatedFreeSpace)
	{
		CRY_ASSERT(freeSpaceIt != rContainer.availableFreeSpaces.end());
		CRY_ASSERT(freeSpaceIt->gridBox.max == rUpdatedFreeSpace.gridBox.max);
		CRY_ASSERT(freeSpaceIt->gridBox.GetVolume() > rUpdatedFreeSpace.gridBox.GetVolume());
		CRY_ASSERT(rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace <= rContainer.capacityVolumeQCU.qcu);
		*freeSpaceIt = rUpdatedFreeSpace;
	}

	static std::vector<ContainerPacking::SFreeSpace>::iterator CargoGrid_ShrinkAndEraseFreeSpace(
		ContainerPacking::SContainer& rContainer,
		std::vector<ContainerPacking::SFreeSpace>::iterator freeSpaceIt,
		const SGridBox& rUpdatedFreeSpaceBox)
	{
		CRY_ASSERT(freeSpaceIt != rContainer.availableFreeSpaces.end());
		CRY_ASSERT(freeSpaceIt->gridBox.max == rUpdatedFreeSpaceBox.max);
		CRY_ASSERT(freeSpaceIt->gridBox.GetVolume() >= rUpdatedFreeSpaceBox.GetVolume());
		rContainer.erasedFreeSpace += rUpdatedFreeSpaceBox.GetVolume();
		CRY_ASSERT(rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace <= rContainer.capacityVolumeQCU.qcu);
		return rContainer.availableFreeSpaces.erase(freeSpaceIt);
	}

	static void CargoGrid_GrowAndUpdateFreeSpace(
		ContainerPacking::SContainer& rContainer,
		std::vector<ContainerPacking::SFreeSpace>::iterator freeSpaceIt,
		const ContainerPacking::SFreeSpace& rUpdatedFreeSpace)
	{
		CRY_ASSERT(freeSpaceIt != rContainer.availableFreeSpaces.end());
		CRY_ASSERT(freeSpaceIt->gridBox.max == rUpdatedFreeSpace.gridBox.max);
		CRY_ASSERT(freeSpaceIt->gridBox.GetVolume() < rUpdatedFreeSpace.gridBox.GetVolume());
		CRY_ASSERT(rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace <= rContainer.capacityVolumeQCU.qcu);
		*freeSpaceIt = rUpdatedFreeSpace;
	}

	bool ValidateCargoGrids(const std::vector<ContainerPacking::SContainer>& rCargoGrids, uint64 validationFlags)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		bool bValid = true;
		if ((validationFlags & VALIDATE_OCCUPANCY) != 0)
		{
			uint64 totalCapacity = 0;
			uint64 totalOccupancy = 0;
			uint64 totalCombined = 0;
			uint64 totalEntriesVolume = 0;

			for (const ContainerPacking::SContainer& rContainer : rCargoGrids)
			{
				uint64 freeSpaceVolume = 0;
				for (const ContainerPacking::SFreeSpace& rFreeSpace : rContainer.availableFreeSpaces)
				{
					CRY_ASSERT((rFreeSpace.gridBox.IsValid()));
					freeSpaceVolume += rFreeSpace.gridBox.GetVolume();
				}

				if (rContainer.availableFreeSpaces.empty())
				{
					CRY_ASSERT((rContainer.capacityVolumeQCU.qcu == (rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace)));
					if (rContainer.capacityVolumeQCU.qcu != (rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace))
					{
						bValid = false;
					}
				}
				else
				{
					CRY_ASSERT((rContainer.capacityVolumeQCU.qcu > (rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace)));
					if (rContainer.capacityVolumeQCU.qcu <= (rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace))
					{
						bValid = false;
					}
				}

				const uint64 combinedSpace = rContainer.currentOccupancyVolumeQCU.qcu + rContainer.erasedFreeSpace + freeSpaceVolume;
				CRY_ASSERT((combinedSpace == rContainer.capacityVolumeQCU.qcu));
				if (combinedSpace != rContainer.capacityVolumeQCU.qcu)
				{
					bValid = false;
				}
				CRY_ASSERT((rContainer.size.GetVolume() == combinedSpace));
				if (rContainer.size.GetVolume() != combinedSpace)
				{
					bValid = false;
				}

				uint64 entriesVolume = 0;
				for (const ContainerPacking::SItem& rCargoEntry : rContainer.items)
				{
					CRY_ASSERT((rCargoEntry.gridBox.IsValid()));
					entriesVolume += rCargoEntry.gridBox.GetVolume();
				}
				CRY_ASSERT((entriesVolume == rContainer.currentOccupancyVolumeQCU.qcu));
				if (entriesVolume != rContainer.currentOccupancyVolumeQCU.qcu)
				{
					bValid = false;
				}

				totalCapacity += rContainer.capacityVolumeQCU.qcu;
				totalOccupancy += rContainer.currentOccupancyVolumeQCU.qcu;
				totalCombined += combinedSpace;
				totalEntriesVolume += entriesVolume;
			}

			CRY_ASSERT((totalCombined == totalCapacity));
			CRY_ASSERT((totalEntriesVolume == totalOccupancy));
			if (totalCombined != totalCapacity || totalEntriesVolume != totalOccupancy)
			{
				bValid = false;
			}
		}

		if ((validationFlags & VALIDATE_FREESPACE_INTERSECTION) != 0)
		{
			for (const ContainerPacking::SContainer& rContainer : rCargoGrids)
			{
				const SGridBox cargoGridBox = SGridBox::FromMinAndSize(ZERO, rContainer.size);
				const size_t freeSpaceCount = rContainer.availableFreeSpaces.size();
				for (size_t i = 0; i < freeSpaceCount; ++i)
				{
					const ContainerPacking::SFreeSpace& rFreeSpaceA = rContainer.availableFreeSpaces[i];
					CRY_ASSERT((cargoGridBox.ContainsBox(rFreeSpaceA.gridBox)));
					if (!cargoGridBox.ContainsBox(rFreeSpaceA.gridBox))
					{
						bValid = false;
					}
					CRY_ASSERT((rFreeSpaceA.gridBox.max.z == cargoGridBox.max.z));
					if (rFreeSpaceA.gridBox.max.z != cargoGridBox.max.z)
					{
						bValid = false;
					}

					bool bFreeSpaceFloating = (rFreeSpaceA.gridBox.min.z > 0);
					if ((validationFlags & VALIDATE_ENTRIES) != 0)
					{
						for (const ContainerPacking::SItem& rCargoEntry : rContainer.items)
						{
							CRY_ASSERT((!rFreeSpaceA.gridBox.IsIntersectBox(rCargoEntry.gridBox)));
							if (rFreeSpaceA.gridBox.IsIntersectBox(rCargoEntry.gridBox))
							{
								bValid = false;
							}

							if (bFreeSpaceFloating && rCargoEntry.gridBox.max.z == rFreeSpaceA.gridBox.min.z - 1)
							{
								const SGridBox supportTestBox(
									Vec3_tpl<uint64>(rCargoEntry.gridBox.min.x, rCargoEntry.gridBox.min.y, rFreeSpaceA.gridBox.min.z),
									Vec3_tpl<uint64>(rCargoEntry.gridBox.max.x, rCargoEntry.gridBox.max.y, rFreeSpaceA.gridBox.min.z));
								if (rFreeSpaceA.gridBox.IsIntersectBox(supportTestBox))
								{
									bFreeSpaceFloating = false;
								}
							}
						}
						CRY_ASSERT((!bFreeSpaceFloating));
						if (bFreeSpaceFloating)
						{
							bValid = false;
						}
					}

					for (size_t j = 0; j < freeSpaceCount; ++j)
					{
						if (i == j)
						{
							continue;
						}
						const ContainerPacking::SFreeSpace& rFreeSpaceB = rContainer.availableFreeSpaces[j];
						CRY_ASSERT((!rFreeSpaceA.gridBox.IsIntersectBox(rFreeSpaceB.gridBox)));
						if (rFreeSpaceA.gridBox.IsIntersectBox(rFreeSpaceB.gridBox))
						{
							bValid = false;
						}
					}
				}
			}
		}

		if ((validationFlags & VALIDATE_ENTRIES) != 0)
		{
			for (const ContainerPacking::SContainer& rContainer : rCargoGrids)
			{
				const SGridBox cargoGridBox = SGridBox::FromMinAndSize(ZERO, rContainer.size);
				const uint64 totalCells = rContainer.size.x * rContainer.size.y * rContainer.size.z;
				const size_t itemCount = rContainer.items.size();
				for (size_t i = 0; i < itemCount; ++i)
				{
					const ContainerPacking::SItem& rCargoEntryA = rContainer.items[i];
					CRY_ASSERT((rCargoEntryA.creationRequest.quantity != 0));
					CRY_ASSERT((cargoGridBox.ContainsBox(rCargoEntryA.gridBox)));
					if (rCargoEntryA.creationRequest.quantity == 0 || !cargoGridBox.ContainsBox(rCargoEntryA.gridBox))
					{
						bValid = false;
					}

					const SCargoGridOccupantProperties* pCargoGridOccupantProperties = InventoryUtils::GetGridOccupantProperties(rCargoEntryA.pEntityClass);
					if (pCargoGridOccupantProperties != nullptr)
					{
						const uint8 supportedFaceUpFlags = static_cast<uint8>(
							(pCargoGridOccupantProperties->Top.faceUpwardAllowed ? (1u << 0) : 0u) |
							(pCargoGridOccupantProperties->Bottom.faceUpwardAllowed ? (1u << 1) : 0u) |
							(pCargoGridOccupantProperties->Front.faceUpwardAllowed ? (1u << 2) : 0u) |
							(pCargoGridOccupantProperties->Back.faceUpwardAllowed ? (1u << 3) : 0u) |
							(pCargoGridOccupantProperties->Right.faceUpwardAllowed ? (1u << 4) : 0u) |
							(pCargoGridOccupantProperties->Left.faceUpwardAllowed ? (1u << 5) : 0u));
						CRY_ASSERT(supportedFaceUpFlags < (1 << (uint8(EPackingFace::NumFaces))));
						CRY_ASSERT((rCargoEntryA.supportedFaceUpFlags == supportedFaceUpFlags));
						CRY_ASSERT((supportedFaceUpFlags & (1 << (uint8(rCargoEntryA.upwardFace)))));

						const uint32 maskStride = uint32(ECargoFaceStackingSupport::COUNT);
						const uint32 stackingSupportFlagsPerFace =
							((1u << uint32(pCargoGridOccupantProperties->Top.stackingSupport)) << (0u * maskStride)) |
							((1u << uint32(pCargoGridOccupantProperties->Bottom.stackingSupport)) << (1u * maskStride)) |
							((1u << uint32(pCargoGridOccupantProperties->Front.stackingSupport)) << (2u * maskStride)) |
							((1u << uint32(pCargoGridOccupantProperties->Back.stackingSupport)) << (3u * maskStride)) |
							((1u << uint32(pCargoGridOccupantProperties->Right.stackingSupport)) << (4u * maskStride)) |
							((1u << uint32(pCargoGridOccupantProperties->Left.stackingSupport)) << (5u * maskStride));
						CRY_ASSERT(stackingSupportFlagsPerFace < ((1 << (uint32(ECargoFaceStackingSupport::COUNT))) << (uint32(EPackingFace::NumFaces) * maskStride)));
						CRY_ASSERT((stackingSupportFlagsPerFace == TStackingSupportFlagsPerFace(rCargoEntryA.stackingSupportFlagsPerFace)));

						for (uint32 faceIdx = 0; faceIdx < uint32(EPackingFace::NumFaces); ++faceIdx)
						{
							const uint32 faceUpFlag = supportedFaceUpFlags & (1u << faceIdx);
							const uint32 faceStackShift = faceIdx * maskStride;
							const bool bStackNone = ((rCargoEntryA.stackingSupportFlagsPerFace >> faceStackShift) & (1u << uint32(ECargoFaceStackingSupport::StackNone))) != 0;
							const bool bSelfStack = ((rCargoEntryA.stackingSupportFlagsPerFace >> faceStackShift) & (1u << uint32(ECargoFaceStackingSupport::StackSelf))) != 0;
							CRY_ASSERT((!(bStackNone && bSelfStack)));

							const ECargoFaceStackingSupport eStackSupport = bStackNone
								? ECargoFaceStackingSupport::StackNone
								: (bSelfStack ? ECargoFaceStackingSupport::StackSelf : ECargoFaceStackingSupport::StackAll);

							switch (static_cast<ContainerPacking::EPackingFace>(faceIdx))
							{
							case ContainerPacking::EPackingFace::Top:
								CRY_ASSERT((pCargoGridOccupantProperties->Top.faceUpwardAllowed == (faceUpFlag != 0)));
								CRY_ASSERT((pCargoGridOccupantProperties->Top.stackingSupport == eStackSupport));
								break;
							case ContainerPacking::EPackingFace::Bottom:
								CRY_ASSERT((pCargoGridOccupantProperties->Bottom.faceUpwardAllowed == (faceUpFlag != 0)));
								CRY_ASSERT((pCargoGridOccupantProperties->Bottom.stackingSupport == eStackSupport));
								break;
							case ContainerPacking::EPackingFace::Front:
								CRY_ASSERT((pCargoGridOccupantProperties->Front.faceUpwardAllowed == (faceUpFlag != 0)));
								CRY_ASSERT((pCargoGridOccupantProperties->Front.stackingSupport == eStackSupport));
								break;
							case ContainerPacking::EPackingFace::Back:
								CRY_ASSERT((pCargoGridOccupantProperties->Back.faceUpwardAllowed == (faceUpFlag != 0)));
								CRY_ASSERT((pCargoGridOccupantProperties->Back.stackingSupport == eStackSupport));
								break;
							case ContainerPacking::EPackingFace::Right:
								CRY_ASSERT((pCargoGridOccupantProperties->Right.faceUpwardAllowed == (faceUpFlag != 0)));
								CRY_ASSERT((pCargoGridOccupantProperties->Right.stackingSupport == eStackSupport));
								break;
							case ContainerPacking::EPackingFace::Left:
								CRY_ASSERT((pCargoGridOccupantProperties->Left.faceUpwardAllowed == (faceUpFlag != 0)));
								CRY_ASSERT((pCargoGridOccupantProperties->Left.stackingSupport == eStackSupport));
								break;
							default:
								CRY_ASSERT(false);
								break;
							}
						}
					}

					if ((validationFlags & VALIDATE_RANKS) != 0)
					{
						CRY_ASSERT((rCargoEntryA.creationRequest.targetRank != kInvalidInventoryContainerItemRank));
						if (rCargoEntryA.creationRequest.targetRank == kInvalidInventoryContainerItemRank)
						{
							bValid = false;
						}
						else
						{
							Vec3_tpl<uint64> posQcu(ZERO);
							SCompressedYPRu8 convertedOrientation(0);
							InventoryUtils::ConvertRankToGridPosAndCYPR(rContainer.size, rContainer.cellSize, rCargoEntryA.creationRequest.targetRank, posQcu, convertedOrientation);

							const Vec3_tpl<float> itemDims = InventoryUtils::GetGridAlignedItemDimensions(rCargoEntryA.creationRequest.entityClassGUID);
							Vec3_tpl<uint64> itemDimensions(ZERO);
							ContainerPacking::GridAlignItemDimensions(itemDims, itemDimensions);
							const Vec3_tpl<uint64> rotatedDims = ContainerPacking::TransformDimensionsByOrientation(itemDimensions, convertedOrientation.Unpack());
							const SGridBox transformedGridBox = SGridBox::FromMinAndSize(posQcu, rotatedDims);
							CRY_ASSERT(transformedGridBox == rCargoEntryA.gridBox);
							CRY_ASSERT(cargoGridBox.ContainsBox(transformedGridBox));

							for (size_t v = 0; v < 8; ++v)
							{
								if (s_boxQCUSizes[v].GetVolume() == itemDimensions.GetVolume())
								{
									CRY_ASSERT(s_boxQCUSizes[v] == itemDimensions);
								}
							}

							Vec3_tpl<uint64> gridPos(ZERO);
							SCompressedYPRu8 orientation(0);
							InventoryUtils::ConvertRankToGridPosAndCYPR(rContainer.size, rContainer.cellSize, rCargoEntryA.creationRequest.targetRank, gridPos, orientation);
							CRY_ASSERT((rCargoEntryA.gridBox.min == gridPos));
							CRY_ASSERT((rCargoEntryA.orientation.angles == orientation.angles));
							CRY_ASSERT((gridPos.x * gridPos.y * gridPos.z < totalCells));
							CRY_ASSERT((cargoGridBox.ContainsBox(rCargoEntryA.gridBox)));
							CRY_ASSERT((gridPos.x < rContainer.size.x));
							CRY_ASSERT((gridPos.y < rContainer.size.y));
							CRY_ASSERT((gridPos.z < rContainer.size.z));

							const CryStringT<char> testRank = InventoryUtils::ConvertGridPosAndCYPRToRank(rContainer.size, rContainer.cellSize, gridPos, orientation);
							CRY_ASSERT((rCargoEntryA.creationRequest.targetRank == testRank));

							const QuatT localTransform = InventoryUtils::ConvertRankToLocalTransform(rContainer.size, rContainer.cellSize, rCargoEntryA.creationRequest.targetRank);
							CRY_ASSERT((localTransform.IsValid()));
							if (!localTransform.IsValid())
							{
								bValid = false;
							}
						}
					}

					bool bCargoEntryFloating = (rCargoEntryA.gridBox.min.z > 0);
					for (size_t j = 0; j < itemCount; ++j)
					{
						if (i == j)
						{
							continue;
						}
						const ContainerPacking::SItem& rCargoEntryB = rContainer.items[j];
						CRY_ASSERT((!rCargoEntryA.gridBox.IsIntersectBox(rCargoEntryB.gridBox)));
						if (rCargoEntryA.gridBox.IsIntersectBox(rCargoEntryB.gridBox))
						{
							bValid = false;
						}

						if (bCargoEntryFloating && rCargoEntryB.gridBox.max.z == rCargoEntryA.gridBox.min.z - 1)
						{
							const SGridBox supportTestBox(
								Vec3_tpl<uint64>(rCargoEntryB.gridBox.min.x, rCargoEntryB.gridBox.min.y, rCargoEntryA.gridBox.min.z),
								Vec3_tpl<uint64>(rCargoEntryB.gridBox.max.x, rCargoEntryB.gridBox.max.y, rCargoEntryA.gridBox.min.z));
							if (rCargoEntryA.gridBox.IsIntersectBox(supportTestBox))
							{
								bCargoEntryFloating = false;
							}
						}
					}
					CRY_ASSERT((!bCargoEntryFloating));
					if (bCargoEntryFloating)
					{
						bValid = false;
					}
				}
			}
		}

		return bValid;
	}

	void CoalesceFreeSpacesInRange(std::vector<ContainerPacking::SFreeSpace>& rAvailableFreeSpaces, size_t startIndex, size_t boundaryIndex)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		CRY_ASSERT(boundaryIndex <= rAvailableFreeSpaces.size());

		for (size_t i = startIndex; i < boundaryIndex; ++i)
		{
			CRY_ASSERT(i < rAvailableFreeSpaces.size());
			ContainerPacking::SFreeSpace& rFreeSpaceA = rAvailableFreeSpaces[i];

			for (size_t j = i + 1; j < boundaryIndex; ++j)
			{
				CRY_ASSERT(j < rAvailableFreeSpaces.size());
				ContainerPacking::SFreeSpace& rFreeSpaceB = rAvailableFreeSpaces[j];
				CRY_ASSERT(rFreeSpaceA.gridBox.max.z == rFreeSpaceB.gridBox.max.z);

				if (rFreeSpaceA.pSelfStackClass != rFreeSpaceB.pSelfStackClass)
				{
					continue;
				}

				if (rFreeSpaceA.gridBox.min.z == rFreeSpaceB.gridBox.min.z)
				{
					const uint64 minXLo = std::min(rFreeSpaceA.gridBox.min.x, rFreeSpaceB.gridBox.min.x);
					const uint64 minXHi = std::max(rFreeSpaceA.gridBox.min.x, rFreeSpaceB.gridBox.min.x);
					const uint64 maxXLo = std::min(rFreeSpaceA.gridBox.max.x, rFreeSpaceB.gridBox.max.x);
					const uint64 maxXHi = std::max(rFreeSpaceA.gridBox.max.x, rFreeSpaceB.gridBox.max.x);
					const uint64 minYLo = std::min(rFreeSpaceA.gridBox.min.y, rFreeSpaceB.gridBox.min.y);
					const uint64 minYHi = std::max(rFreeSpaceA.gridBox.min.y, rFreeSpaceB.gridBox.min.y);
					const uint64 maxYLo = std::min(rFreeSpaceA.gridBox.max.y, rFreeSpaceB.gridBox.max.y);
					const uint64 maxYHi = std::max(rFreeSpaceA.gridBox.max.y, rFreeSpaceB.gridBox.max.y);

					const bool bMergeAlongY = (minXLo == minXHi) && (maxXLo == maxXHi) && (maxYLo + 1 == minYHi);
					const bool bMergeAlongX = (maxXLo + 1 == minXHi) && (minYLo == minYHi) && (maxYLo == maxYHi);

					if (bMergeAlongY || bMergeAlongX)
					{
						rFreeSpaceA.gridBox.Add(rFreeSpaceB.gridBox);
						rAvailableFreeSpaces.erase(rAvailableFreeSpaces.begin() + j);
						--j;
						--boundaryIndex;
					}
				}
			}
		}
	}

	void CoalesceFreeSpaces(std::vector<ContainerPacking::SFreeSpace>& rAvailableFreeSpaces)
	{
		size_t prevSize = rAvailableFreeSpaces.size();
		do
		{
			prevSize = rAvailableFreeSpaces.size();
			CoalesceFreeSpacesInRange(rAvailableFreeSpaces, 0, rAvailableFreeSpaces.size());
		}
		while (prevSize != rAvailableFreeSpaces.size());
	}

	static void CoalesceGeneratedFreeSpaces(std::vector<ContainerPacking::SFreeSpace>& rAvailableFreeSpaces)
	{
		size_t prevSize = static_cast<size_t>(-1);
		while (prevSize != rAvailableFreeSpaces.size())
		{
			prevSize = rAvailableFreeSpaces.size();
			CoalesceFreeSpaces(rAvailableFreeSpaces);
		}
	}

	ECargoPackingResult GenerateFreeSpaces(ContainerPacking::SContainer& rContainer)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		const uint64 existingOccupancy = rContainer.currentOccupancyVolumeQCU.qcu;
		rContainer.currentOccupancyVolumeQCU.qcu = 0;
		rContainer.availableFreeSpaces.clear();
		rContainer.erasedFreeSpace = 0;

		const SGridBox fullContainerBox = SGridBox::FromSize(rContainer.size);
		rContainer.availableFreeSpaces.emplace_back(ContainerPacking::SFreeSpace(fullContainerBox, nullptr));

		if (rContainer.items.empty() && rContainer.occlusions.empty())
		{
			CRY_ASSERT(existingOccupancy == 0);
			return ECargoPackingResult::Success;
		}

		CRY_ASSERT(existingOccupancy > 0 || !rContainer.occlusions.empty());

		const bool bStepAlongX = (rContainer.size.x >= 250ULL);
		const uint64 stepAxisX = bStepAlongX ? 1ULL : 0ULL;
		const uint64 stepAxisY = bStepAlongX ? 0ULL : 1ULL;

		if (bStepAlongX)
		{
			std::sort(
				rContainer.items.begin(),
				rContainer.items.end(),
				[](const ContainerPacking::SItem& rEntryA, const ContainerPacking::SItem& rEntryB)
				{
					if (rEntryA.gridBox.min.z != rEntryB.gridBox.min.z)
					{
						return rEntryA.gridBox.min.z < rEntryB.gridBox.min.z;
					}
					if (rEntryA.gridBox.min.y != rEntryB.gridBox.min.y)
					{
						return rEntryA.gridBox.min.y < rEntryB.gridBox.min.y;
					}
					CRY_ASSERT(rEntryA.gridBox.min.x != rEntryB.gridBox.min.x);
					return rEntryA.gridBox.min.x < rEntryB.gridBox.min.x;
				});

			std::sort(
				rContainer.occlusions.begin(),
				rContainer.occlusions.end(),
				[](const SGridBox& rBoxA, const SGridBox& rBoxB)
				{
					if (rBoxA.min.z != rBoxB.min.z)
					{
						return rBoxA.min.z < rBoxB.min.z;
					}
					if (rBoxA.min.y != rBoxB.min.y)
					{
						return rBoxA.min.y < rBoxB.min.y;
					}
					return rBoxA.min.x < rBoxB.min.x;
				});
		}
		else
		{
			std::sort(
				rContainer.items.begin(),
				rContainer.items.end(),
				[](const ContainerPacking::SItem& rEntryA, const ContainerPacking::SItem& rEntryB)
				{
					if (rEntryA.gridBox.min.z != rEntryB.gridBox.min.z)
					{
						return rEntryA.gridBox.min.z < rEntryB.gridBox.min.z;
					}
					if (rEntryA.gridBox.min.x != rEntryB.gridBox.min.x)
					{
						return rEntryA.gridBox.min.x < rEntryB.gridBox.min.x;
					}
					CRY_ASSERT(rEntryA.gridBox.min.y != rEntryB.gridBox.min.y);
					return rEntryA.gridBox.min.y < rEntryB.gridBox.min.y;
				});

			std::sort(
				rContainer.occlusions.begin(),
				rContainer.occlusions.end(),
				[](const SGridBox& rBoxA, const SGridBox& rBoxB)
				{
					if (rBoxA.min.z != rBoxB.min.z)
					{
						return rBoxA.min.z < rBoxB.min.z;
					}
					if (rBoxA.min.x != rBoxB.min.x)
					{
						return rBoxA.min.x < rBoxB.min.x;
					}
					return rBoxA.min.y < rBoxB.min.y;
				});
		}

		std::vector<ContainerPacking::SItem>& rCargoEntries = rContainer.items;
		size_t cursor = 0;
		while (cursor < rCargoEntries.size())
		{
			std::sort(
				rContainer.availableFreeSpaces.begin(),
				rContainer.availableFreeSpaces.end(),
				[](const ContainerPacking::SFreeSpace& rA, const ContainerPacking::SFreeSpace& rB)
				{
					if (rA.gridBox.min.z != rB.gridBox.min.z)
					{
						return rA.gridBox.min.z < rB.gridBox.min.z;
					}
					if (rA.gridBox.min.y != rB.gridBox.min.y)
					{
						return rA.gridBox.min.y < rB.gridBox.min.y;
					}
					CRY_ASSERT(rA.gridBox.min.x != rB.gridBox.min.x);
					return rA.gridBox.min.x < rB.gridBox.min.x;
				});

			if (rContainer.availableFreeSpaces.empty())
			{
				CRY_ASSERT(existingOccupancy == rContainer.currentOccupancyVolumeQCU.qcu);
				break;
			}

			const size_t startBlockCursor = cursor;
			const ContainerPacking::SItem& rStartEntry = rCargoEntries[cursor];
			const uint32 startUpwardSupport = rStartEntry.stackingSupportFlagsPerFace >> (3 * static_cast<uint8>(rStartEntry.upwardFace));
			const bool bBlockStackNone = (startUpwardSupport & (1u << static_cast<uint32>(ECargoFaceStackingSupport::StackNone))) != 0;
			const bool bBlockStackSelf = (startUpwardSupport & (1u << static_cast<uint32>(ECargoFaceStackingSupport::StackSelf))) != 0;
			const IEntityClass* pBlockSelfStackingClass = bBlockStackSelf ? rStartEntry.pEntityClass : nullptr;

			const SGridBox blockEntryGridBox = rStartEntry.gridBox;
			CRY_ASSERT(SGridBox::FromMinAndSize(ZERO, rContainer.size).ContainsBox(blockEntryGridBox));

			const Vec3_tpl<uint64> blockEntrySize = blockEntryGridBox.GetSize();
			const uint64 stepX = stepAxisX * blockEntrySize.x;
			const uint64 stepY = stepAxisY * blockEntrySize.y;

			uint64 expectedMinX = blockEntryGridBox.min.x;
			uint64 expectedMinY = blockEntryGridBox.min.y;
			uint64 expectedMaxX = blockEntryGridBox.max.x;
			uint64 expectedMaxY = blockEntryGridBox.max.y;

			while (cursor + 1 < rCargoEntries.size())
			{
				++cursor;
				const ContainerPacking::SItem& rNextEntry = rCargoEntries[cursor];
				const uint32 nextUpwardSupport = rNextEntry.stackingSupportFlagsPerFace >> (3 * static_cast<uint8>(rNextEntry.upwardFace));
				const bool bNextStackNone = (nextUpwardSupport & (1u << static_cast<uint32>(ECargoFaceStackingSupport::StackNone))) != 0;
				const bool bNextStackSelf = (nextUpwardSupport & (1u << static_cast<uint32>(ECargoFaceStackingSupport::StackSelf))) != 0;

				if (rNextEntry.pEntityClass != rStartEntry.pEntityClass && (bNextStackNone != bBlockStackNone || bNextStackSelf || bBlockStackSelf))
				{
					--cursor;
					break;
				}

				expectedMinX += stepX;
				expectedMinY += stepY;
				expectedMaxX += stepX;
				expectedMaxY += stepY;

				if (rNextEntry.gridBox.min.x != expectedMinX ||
					rNextEntry.gridBox.min.y != expectedMinY ||
					rNextEntry.gridBox.max.x != expectedMaxX ||
					rNextEntry.gridBox.max.y != expectedMaxY ||
					rNextEntry.gridBox.min.z != blockEntryGridBox.min.z ||
					rNextEntry.gridBox.max.z != blockEntryGridBox.max.z)
				{
					--cursor;
					break;
				}

				const SGridBox mergedCheckBox(blockEntryGridBox.min, rNextEntry.gridBox.max);
				CRY_ASSERT(SGridBox::FromMinAndSize(ZERO, rContainer.size).ContainsBox(mergedCheckBox));
			}

			CRY_ASSERT(startBlockCursor <= cursor);
			CRY_ASSERT(cursor < rCargoEntries.size());

			const SGridBox fullBlock(blockEntryGridBox.min, rCargoEntries[cursor].gridBox.max);
			CRY_ASSERT(fullBlock.IsValid());
			CRY_ASSERT(SGridBox::FromMinAndSize(ZERO, rContainer.size).ContainsBox(fullBlock));

			rContainer.currentOccupancyVolumeQCU.qcu += fullBlock.GetVolume();
			const ECargoPackingResult segmentResult = SegmentFreeSpaceByBlockInsert(rContainer, fullBlock, EFreeSpaceInsertType::Item, bBlockStackNone, pBlockSelfStackingClass);
			if (segmentResult != ECargoPackingResult::Success)
			{
				return segmentResult;
			}

			++cursor;
		}

		for (const SGridBox& rOcclusion : rContainer.occlusions)
		{
			const ECargoPackingResult segmentResult = SegmentFreeSpaceByBlockInsert(rContainer, rOcclusion, EFreeSpaceInsertType::Occlusion, true, nullptr);
			if (segmentResult != ECargoPackingResult::Success)
			{
				return segmentResult;
			}
		}

		CRY_ASSERT(existingOccupancy == rContainer.currentOccupancyVolumeQCU.qcu);
		return ECargoPackingResult::Success;
	}

	ECargoPackingResult SegmentFreeSpaceByBlockInsert(
		ContainerPacking::SContainer& rContainer,
		SGridBox fullBlock,
		EFreeSpaceInsertType insertType,
		bool bBlockStackNone,
		const IEntityClass* pBlockSelfStackingClass)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		enum class EAddType : uint8
		{
			Split = 0,
			Full = 1
		};

		struct SAddedFreeSpace
		{
			SAddedFreeSpace(ContainerPacking::SFreeSpace _freeSpace, const SGridBox& _associatedBlockSegment, EAddType _addType)
				: freeSpace(_freeSpace)
				, associatedBlockSegment(_associatedBlockSegment)
				, addType(_addType)
			{
			}

			ContainerPacking::SFreeSpace freeSpace;
			SGridBox associatedBlockSegment;
			EAddType addType;
		};

		const SGridSquare fullSquare = fullBlock.FlattenZ();
		uint64 remainingArea = fullSquare.GetArea();

		std::vector<SAddedFreeSpace, TempAllocator<SAddedFreeSpace>> pendingFreeSpaceAdds;
		pendingFreeSpaceAdds.reserve(8);
		std::vector<SGridBox, TempAllocator<SGridBox>> blockSegments;
		blockSegments.reserve(8);

		SGridBox mergedSegments;
		std::vector<ContainerPacking::SFreeSpace>::iterator freeSpaceIt = rContainer.availableFreeSpaces.begin();
		while (freeSpaceIt != rContainer.availableFreeSpaces.end() && remainingArea > 0)
		{
			const ContainerPacking::SFreeSpace freeSpace = *freeSpaceIt;
			const SGridBox freeSpaceGridBox = freeSpace.gridBox;
			CRY_ASSERT(freeSpaceGridBox.max.z == rContainer.size.z - 1);

			const SGridSquare freeSpaceSquare = freeSpaceGridBox.FlattenZ();
			const SGridSquare squareIntersection = freeSpaceSquare.GetIntersection(fullSquare);
			if (squareIntersection.IsInvalid())
			{
				++freeSpaceIt;
				continue;
			}

			CRY_ASSERT(fullSquare.ContainsSquare(squareIntersection));

			const uint64 blockMinZ = (insertType == EFreeSpaceInsertType::Occlusion) ? freeSpaceGridBox.min.z : fullBlock.min.z;
			const uint64 blockMaxZ = (insertType == EFreeSpaceInsertType::Occlusion) ? freeSpaceGridBox.max.z : fullBlock.max.z;
			const SGridBox block(
				Vec3_tpl<uint64>(squareIntersection.min.x, squareIntersection.min.y, blockMinZ),
				Vec3_tpl<uint64>(squareIntersection.max.x, squareIntersection.max.y, blockMaxZ));

			if (insertType != EFreeSpaceInsertType::Occlusion && block.min.z != freeSpaceGridBox.min.z)
			{
				++freeSpaceIt;
				continue;
			}

			CRY_ASSERT(fullBlock.ContainsBox(block));
			CRY_ASSERT(SGridBox::FromMinAndSize(ZERO, rContainer.size).ContainsBox(block));
			CRY_ASSERT(freeSpaceIt->gridBox.ContainsBox(block));

			const uint64 intersectionArea = squareIntersection.GetArea();
			CRY_ASSERT(intersectionArea <= remainingArea);
			remainingArea -= intersectionArea;

			blockSegments.emplace_back(block);
			mergedSegments.Add(block);
			CRY_ASSERT(SGridBox::FromMinAndSize(ZERO, rContainer.size).ContainsBox(mergedSegments));
			CRY_ASSERT(insertType == EFreeSpaceInsertType::Occlusion || fullBlock.ContainsBox(mergedSegments));
			for (size_t segA = 0; segA < blockSegments.size(); ++segA)
			{
				const SGridBox& rBlockSegment = blockSegments[segA];
				for (size_t segB = segA + 1; segB < blockSegments.size(); ++segB)
				{
					const SGridBox& rBlockSegment2 = blockSegments[segB];
					CRY_ASSERT(!rBlockSegment.IsIntersectBox(rBlockSegment2));
				}
			}
			CRY_ASSERT(mergedSegments.GetVolume() <= fullBlock.GetVolume());
			if (remainingArea == 0)
			{
				CRY_ASSERT(insertType == EFreeSpaceInsertType::Occlusion || mergedSegments == fullBlock);
			}

			const Vec3_tpl<uint64> freeSpaceSize = freeSpaceGridBox.GetSize();
			CRY_ASSERT(freeSpaceSize.GetVolume() > 0);
			CRY_ASSERT(!freeSpace.pSelfStackClass || freeSpace.pSelfStackClass == pBlockSelfStackingClass);

			const Vec3_tpl<uint64> blockSize = block.GetSize();
			CRY_ASSERT(blockSize.GetVolume() > 0);
			CRY_ASSERT(blockSize.z <= freeSpaceSize.z);
			CRY_ASSERT(block.min.z == freeSpaceGridBox.min.z);
			CRY_ASSERT(block.GetVolume() <= freeSpaceSize.GetVolume());

			const uint64 blockOccupyVolume = (insertType == EFreeSpaceInsertType::Occlusion) ? 0ULL : block.GetVolume();
			const bool bFullX = (blockSize.x == freeSpaceSize.x);
			const bool bFullY = (blockSize.y == freeSpaceSize.y);
			const bool bFullZ = (blockSize.z == freeSpaceSize.z);

			if (bFullX && bFullY && bFullZ)
			{
				CRY_ASSERT(block.min == freeSpaceGridBox.min && block.max == freeSpaceGridBox.max);
				freeSpaceIt = CargoGrid_OccupyFreeSpace(rContainer, freeSpaceIt, blockOccupyVolume);
			}
			else if (bFullX && bFullY)
			{
				CRY_ASSERT(insertType != EFreeSpaceInsertType::Occlusion);
				CRY_ASSERT(block.min == freeSpaceGridBox.min);
				ContainerPacking::SFreeSpace updatedFreeSpace(
					SGridBox(
						Vec3_tpl<uint64>(freeSpaceGridBox.min.x, freeSpaceGridBox.min.y, block.max.z + 1),
						freeSpaceGridBox.max),
					pBlockSelfStackingClass);
				CRY_ASSERT(updatedFreeSpace.gridBox.min.z <= updatedFreeSpace.gridBox.max.z);
				if (bBlockStackNone)
				{
					freeSpaceIt = CargoGrid_ShrinkAndEraseFreeSpace(rContainer, freeSpaceIt, updatedFreeSpace.gridBox);
				}
				else
				{
					CargoGrid_ShrinkAndUpdateFreeSpace(rContainer, freeSpaceIt, updatedFreeSpace);
					++freeSpaceIt;
				}
			}
			else if (bFullX)
			{
				freeSpaceIt = CargoGrid_OccupyFreeSpace(rContainer, freeSpaceIt, blockOccupyVolume);

				if (block.min.y > freeSpaceGridBox.min.y)
				{
					ContainerPacking::SFreeSpace freeSpaceA(
						SGridBox(
							freeSpaceGridBox.min,
							Vec3_tpl<uint64>(freeSpaceGridBox.max.x, block.min.y - 1, freeSpaceGridBox.max.z)),
						freeSpace.pSelfStackClass);
					CRY_ASSERT(freeSpaceA.gridBox.min.z <= freeSpaceA.gridBox.max.z);
					pendingFreeSpaceAdds.emplace_back(freeSpaceA, block, EAddType::Full);
				}

				if (block.max.y < freeSpaceGridBox.max.y)
				{
					ContainerPacking::SFreeSpace freeSpaceB(
						SGridBox(
							Vec3_tpl<uint64>(freeSpaceGridBox.min.x, block.max.y + 1, freeSpaceGridBox.min.z),
							freeSpaceGridBox.max),
						freeSpace.pSelfStackClass);
					CRY_ASSERT(freeSpaceB.gridBox.min.z <= freeSpaceB.gridBox.max.z);
					pendingFreeSpaceAdds.emplace_back(freeSpaceB, block, EAddType::Full);
				}

				if (!bFullZ && !bBlockStackNone)
				{
					ContainerPacking::SFreeSpace aboveSpace(
						SGridBox(
							Vec3_tpl<uint64>(block.min.x, block.min.y, block.max.z + 1),
							Vec3_tpl<uint64>(block.max.x, block.max.y, freeSpaceGridBox.max.z)),
						pBlockSelfStackingClass);
					pendingFreeSpaceAdds.emplace_back(aboveSpace, block, EAddType::Full);
				}
			}
			else if (bFullY)
			{
				freeSpaceIt = CargoGrid_OccupyFreeSpace(rContainer, freeSpaceIt, blockOccupyVolume);

				if (block.min.x > freeSpaceGridBox.min.x)
				{
					ContainerPacking::SFreeSpace freeSpaceA(
						SGridBox(
							freeSpaceGridBox.min,
							Vec3_tpl<uint64>(block.min.x - 1, freeSpaceGridBox.max.y, freeSpaceGridBox.max.z)),
						freeSpace.pSelfStackClass);
					CRY_ASSERT(freeSpaceA.gridBox.min.y <= freeSpaceA.gridBox.max.y);
					pendingFreeSpaceAdds.emplace_back(freeSpaceA, block, EAddType::Full);
				}

				if (block.max.x < freeSpaceGridBox.max.x)
				{
					ContainerPacking::SFreeSpace freeSpaceB(
						SGridBox(
							Vec3_tpl<uint64>(block.max.x + 1, freeSpaceGridBox.min.y, freeSpaceGridBox.min.z),
							freeSpaceGridBox.max),
						freeSpace.pSelfStackClass);
					CRY_ASSERT(freeSpaceB.gridBox.min.z <= freeSpaceB.gridBox.max.z);
					pendingFreeSpaceAdds.emplace_back(freeSpaceB, block, EAddType::Full);
				}

				if (!bFullZ && !bBlockStackNone)
				{
					ContainerPacking::SFreeSpace aboveSpace(
						SGridBox(
							Vec3_tpl<uint64>(block.min.x, block.min.y, block.max.z + 1),
							Vec3_tpl<uint64>(block.max.x, block.max.y, freeSpaceGridBox.max.z)),
						pBlockSelfStackingClass);
					pendingFreeSpaceAdds.emplace_back(aboveSpace, block, EAddType::Full);
				}
			}
			else
			{
				enum ESubSpaceIndex : uint8
				{
					SPACE_A = 0,
					SPACE_B = 1,
					SPACE_C = 2,
					SPACE_D = 3,
					SPACE_E = 4,
					SPACE_UNUSED = 5,
					SPACE_STAR = 6,
					SPACE_STAR2 = 7,
					SPACE_STAR3 = 8,
					SPACE_STAR4 = 9,
					NUM_SUBSPACES = 10
				};

				ContainerPacking::SFreeSpace freeSpaces[NUM_SUBSPACES];
				for (uint8 idx = 0; idx < NUM_SUBSPACES; ++idx)
				{
					freeSpaces[idx] = ContainerPacking::SFreeSpace(SGridBox(), freeSpace.pSelfStackClass);
				}

				if (block.max.x < freeSpaceGridBox.max.x)
				{
					const Vec3_tpl<uint64> min(block.max.x + 1, block.min.y, freeSpaceGridBox.min.z);
					const Vec3_tpl<uint64> max(freeSpaceGridBox.max.x, block.max.y, freeSpaceGridBox.max.z);
					CRY_ASSERT(min.x <= max.x && min.y <= max.y);
					freeSpaces[SPACE_A].gridBox = SGridBox(min, max);
					CRY_ASSERT(freeSpaces[SPACE_A].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				if (block.max.y < freeSpaceGridBox.max.y)
				{
					const Vec3_tpl<uint64> min(block.min.x, block.max.y + 1, freeSpaceGridBox.min.z);
					const Vec3_tpl<uint64> max(block.max.x, freeSpaceGridBox.max.y, freeSpaceGridBox.max.z);
					CRY_ASSERT(min.x <= max.x && min.y <= max.y);
					freeSpaces[SPACE_B].gridBox = SGridBox(min, max);
					CRY_ASSERT(freeSpaces[SPACE_B].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				if (block.min.x > freeSpaceGridBox.min.x)
				{
					const Vec3_tpl<uint64> min(freeSpaceGridBox.min.x, block.min.y, freeSpaceGridBox.min.z);
					const Vec3_tpl<uint64> max(block.min.x - 1, block.max.y, freeSpaceGridBox.max.z);
					CRY_ASSERT(min.x <= max.x && min.y <= max.y);
					freeSpaces[SPACE_C].gridBox = SGridBox(min, max);
					CRY_ASSERT(freeSpaces[SPACE_C].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				if (block.min.y > freeSpaceGridBox.min.y)
				{
					const Vec3_tpl<uint64> min(block.min.x, freeSpaceGridBox.min.y, freeSpaceGridBox.min.z);
					const Vec3_tpl<uint64> max(block.max.x, block.min.y - 1, freeSpaceGridBox.max.z);
					CRY_ASSERT(min.x <= max.x && min.y <= max.y);
					freeSpaces[SPACE_D].gridBox = SGridBox(min, max);
					CRY_ASSERT(freeSpaces[SPACE_D].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				if (!bBlockStackNone && block.max.z < freeSpaceGridBox.max.z)
				{
					freeSpaces[SPACE_E].gridBox = SGridBox(
						Vec3_tpl<uint64>(block.min.x, block.min.y, block.max.z + 1),
						Vec3_tpl<uint64>(block.max.x, block.max.y, freeSpaceGridBox.max.z));
					freeSpaces[SPACE_E].pSelfStackClass = pBlockSelfStackingClass;
					CRY_ASSERT(freeSpaces[SPACE_E].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				if (block.max.x < freeSpaceGridBox.max.x && block.max.y < freeSpaceGridBox.max.y)
				{
					const Vec3_tpl<uint64> min(block.max.x + 1, block.max.y + 1, freeSpaceGridBox.min.z);
					const Vec3_tpl<uint64> max(freeSpaceGridBox.max.x, freeSpaceGridBox.max.y, freeSpaceGridBox.max.z);
					CRY_ASSERT(min.x <= max.x && min.y <= max.y);
					freeSpaces[SPACE_STAR].gridBox = SGridBox(min, max);
					CRY_ASSERT(freeSpaces[SPACE_STAR].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				if (block.min.x > freeSpaceGridBox.min.x && block.max.y < freeSpaceGridBox.max.y)
				{
					const Vec3_tpl<uint64> min(freeSpaceGridBox.min.x, block.max.y + 1, freeSpaceGridBox.min.z);
					const Vec3_tpl<uint64> max(block.min.x - 1, freeSpaceGridBox.max.y, freeSpaceGridBox.max.z);
					CRY_ASSERT(min.x <= max.x && min.y <= max.y);
					freeSpaces[SPACE_STAR2].gridBox = SGridBox(min, max);
					CRY_ASSERT(freeSpaces[SPACE_STAR2].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				if (block.min.x > freeSpaceGridBox.min.x && block.min.y > freeSpaceGridBox.min.y)
				{
					const Vec3_tpl<uint64> min(freeSpaceGridBox.min.x, freeSpaceGridBox.min.y, freeSpaceGridBox.min.z);
					const Vec3_tpl<uint64> max(block.min.x - 1, block.min.y - 1, freeSpaceGridBox.max.z);
					CRY_ASSERT(min.x <= max.x && min.y <= max.y);
					freeSpaces[SPACE_STAR3].gridBox = SGridBox(min, max);
					CRY_ASSERT(freeSpaces[SPACE_STAR3].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				if (block.max.x < freeSpaceGridBox.max.x && block.min.y > freeSpaceGridBox.min.y)
				{
					const Vec3_tpl<uint64> min(block.max.x + 1, freeSpaceGridBox.min.y, freeSpaceGridBox.min.z);
					const Vec3_tpl<uint64> max(freeSpaceGridBox.max.x, block.min.y - 1, freeSpaceGridBox.max.z);
					CRY_ASSERT(min.x <= max.x && min.y <= max.y);
					freeSpaces[SPACE_STAR4].gridBox = SGridBox(min, max);
					CRY_ASSERT(freeSpaces[SPACE_STAR4].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				uint64 qcuVolumes[4] = {};
				uint8 largestSpaceIndex = SPACE_A;
				for (uint8 s = SPACE_A; s <= SPACE_D; ++s)
				{
					qcuVolumes[s] = freeSpaces[s].gridBox.GetVolume();
					CRY_ASSERT(qcuVolumes[s] < freeSpaceSize.GetVolume());
					if (qcuVolumes[s] > qcuVolumes[largestSpaceIndex])
					{
						largestSpaceIndex = s;
					}
				}

				CRY_ASSERT(largestSpaceIndex >= SPACE_A && largestSpaceIndex <= SPACE_D);
				CRY_ASSERT(qcuVolumes[largestSpaceIndex] > 0);

				const uint8 starSpace1 = static_cast<uint8>(SPACE_STAR + largestSpaceIndex);
				CRY_ASSERT(starSpace1 >= SPACE_STAR && starSpace1 <= SPACE_STAR4);
				const uint8 starSpace2 = static_cast<uint8>(SPACE_STAR + ((largestSpaceIndex + 1) & 3));
				CRY_ASSERT(starSpace2 >= SPACE_STAR && starSpace2 <= SPACE_STAR4);
				const uint8 starSpace3 = static_cast<uint8>(SPACE_STAR + ((largestSpaceIndex + 2) & 3));
				CRY_ASSERT(starSpace3 >= SPACE_STAR && starSpace3 <= SPACE_STAR4);
				const uint8 starSpace4 = static_cast<uint8>(SPACE_STAR + ((largestSpaceIndex + 3) & 3));
				CRY_ASSERT(starSpace4 >= SPACE_STAR && starSpace4 <= SPACE_STAR4);

				const uint8 space1 = largestSpaceIndex;
				CRY_ASSERT(space1 >= SPACE_A && space1 <= SPACE_D);
				const uint8 spaceNext = static_cast<uint8>((largestSpaceIndex + 1) & 3);
				const uint8 spaceOpp = static_cast<uint8>((largestSpaceIndex + 2) & 3);
				const uint8 spacePrev = static_cast<uint8>((largestSpaceIndex + 3) & 3);

				CRY_ASSERT(freeSpaces[space1].gridBox.IsValid());
				if (freeSpaces[starSpace1].gridBox.IsValid())
				{
					freeSpaces[space1].gridBox.Add(freeSpaces[starSpace1].gridBox);
					CRY_ASSERT(freeSpaces[space1].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}
				if (freeSpaces[starSpace4].gridBox.IsValid())
				{
					freeSpaces[space1].gridBox.Add(freeSpaces[starSpace4].gridBox);
					CRY_ASSERT(freeSpaces[space1].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}
				if (freeSpaces[starSpace2].gridBox.IsValid())
				{
					const uint8 accumulate1 = (qcuVolumes[spaceOpp] >= qcuVolumes[spaceNext]) ? spaceOpp : spaceNext;
					CRY_ASSERT(qcuVolumes[accumulate1] > 0);
					freeSpaces[accumulate1].gridBox.Add(freeSpaces[starSpace2].gridBox);
					CRY_ASSERT(freeSpaces[accumulate1].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}
				if (freeSpaces[starSpace3].gridBox.IsValid())
				{
					const uint8 accumulate2 = (qcuVolumes[spaceOpp] >= qcuVolumes[spacePrev]) ? spaceOpp : spacePrev;
					CRY_ASSERT(qcuVolumes[accumulate2] > 0);
					freeSpaces[accumulate2].gridBox.Add(freeSpaces[starSpace3].gridBox);
					CRY_ASSERT(freeSpaces[accumulate2].gridBox.GetVolume() < freeSpaceSize.GetVolume());
				}

				freeSpaceIt = CargoGrid_OccupyFreeSpace(rContainer, freeSpaceIt, blockOccupyVolume);

				for (uint8 idx = SPACE_A; idx <= SPACE_E; ++idx)
				{
					const ContainerPacking::SFreeSpace& rFreeSpace = freeSpaces[idx];
					CRY_ASSERT(rFreeSpace.pSelfStackClass != kInvalidSelfStackClass);
					if (rFreeSpace.gridBox.IsValid())
					{
						switch (idx)
						{
						case SPACE_A:
						case SPACE_B:
						case SPACE_C:
						case SPACE_D:
						case SPACE_E:
							pendingFreeSpaceAdds.emplace_back(rFreeSpace, block, EAddType::Split);
							break;
						default:
							CRY_ASSERT(false);
							break;
						}
					}
				}
			}
		}

		for (size_t i = 0; i < pendingFreeSpaceAdds.size(); ++i)
		{
			const SAddedFreeSpace& rPendingAddA = pendingFreeSpaceAdds[i];
			for (size_t j = i + 1; j < pendingFreeSpaceAdds.size(); ++j)
			{
				const SAddedFreeSpace& rPendingAddB = pendingFreeSpaceAdds[j];
				CRY_ASSERT(!rPendingAddA.freeSpace.gridBox.IsIntersectBox(rPendingAddB.freeSpace.gridBox));
			}
			for (const SGridBox& rBlockSegment : blockSegments)
			{
				CRY_ASSERT(!rPendingAddA.freeSpace.gridBox.IsIntersectBox(rBlockSegment));
			}
			CargoGrid_AddFreeSpace(rContainer, rPendingAddA.freeSpace);
		}

		if (remainingArea != 0 && insertType != EFreeSpaceInsertType::Occlusion)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Packing system Failed to find free space to contain block during initial free space generation!? Failed for the grid class named [$$].",
				rContainer.pContainerClass ? rContainer.pContainerClass->GetName() : "(unknown)");
			return ECargoPackingResult::InitialFreeSpaceGenerationFailed;
		}

		if (!pendingFreeSpaceAdds.empty())
		{
			CoalesceFreeSpaces(rContainer.availableFreeSpaces);
		}

		return ECargoPackingResult::Success;
	}

	ECargoPackingResult MergeFreeSpacesByBlockExtract(
		ContainerPacking::SContainer& rContainer,
		SGridBox extractedBlock,
		bool bBlockSupportsSelfStacking,
		const IEntityClass* pBlockSelfStackingClass)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		const SGridSquare extractedSquare(extractedBlock.min.x, extractedBlock.min.y, extractedBlock.max.x, extractedBlock.max.y);
		CRY_ASSERT(extractedBlock.max.z < rContainer.size.z);
		CRY_ASSERT(SGridBox::FromSize(rContainer.size).ContainsBox(extractedBlock));

		const SGridBox mergedBox(extractedBlock.min, Vec3_tpl<uint64>(extractedBlock.max.x, extractedBlock.max.y, rContainer.size.z - 1));
		const ContainerPacking::SFreeSpace newSpace(mergedBox, pBlockSelfStackingClass);

		bool bFoundAboveSpace = false;
		for (std::vector<ContainerPacking::SFreeSpace>::iterator freeSpaceIt = rContainer.availableFreeSpaces.begin();
			freeSpaceIt != rContainer.availableFreeSpaces.end();
			++freeSpaceIt)
		{
			const SGridSquare fsSquare(freeSpaceIt->gridBox.min.x, freeSpaceIt->gridBox.min.y, freeSpaceIt->gridBox.max.x, freeSpaceIt->gridBox.max.y);
			if (fsSquare == extractedSquare)
			{
				CargoGrid_GrowAndUpdateFreeSpace(rContainer, freeSpaceIt, newSpace);
				bFoundAboveSpace = true;
			}
			else
			{
				CRY_ASSERT(!extractedSquare.IsIntersectSquare(fsSquare));
			}
		}

		if (!bFoundAboveSpace)
		{
			CRY_ASSERT(extractedBlock.max.z == rContainer.size.z - 1);
			CargoGrid_VacateFreeSpace(rContainer, newSpace);
		}

		CoalesceGeneratedFreeSpaces(rContainer.availableFreeSpaces);
		return ECargoPackingResult::Success;
	}

	template <typename TPopulatePlanFn>
	static ECargoPackingResult InitializePackingPlan_Impl(
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		EPackingPlanInitFlags initFlags,
		ContainerPacking::SPackingPlan& rPackingPlan,
		TPopulatePlanFn populatePlanFn)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		CRY_ASSERT(rPackingPlan.initState == SPackingPlan::EInitializationState::Uninitialized);
		rPackingPlan.initState = ContainerPacking::SPackingPlan::EInitializationState::Error;
		rPackingPlan.containers.clear();

		std::vector<std::pair<CryGUID, ContainerPacking::SItem>, TempAllocator<std::pair<CryGUID, ContainerPacking::SItem>>> cachedCargoEntries;
		cachedCargoEntries.reserve(16);

		const char* parentClassName = pParentClass ? pParentClass->GetName() : "(unknown)";
		ECargoPackingResult result = populatePlanFn(parentClassName, cachedCargoEntries, rPackingPlan);
		if (result == ECargoPackingResult::Success)
		{
			for (ContainerPacking::SContainer& rContainer : rPackingPlan.containers)
			{
				rContainer.numEntriesBeforePacking = rContainer.items.size();
			}

			if ((initFlags & ePIF_GenerateFreeSpaces) != 0)
			{
				for (ContainerPacking::SContainer& rContainer : rPackingPlan.containers)
				{
					result = GenerateFreeSpaces(rContainer);
					if (result != ECargoPackingResult::Success)
					{
						CIG_TRACE_ERROR(
							{ ETraceTag::Cargo },
							"Failed to generate free spaces for cargo grid for the reason [$$]! Failed for parent with the entity id [$$] of the entity class [$$]",
							SerializedMetaDataEnumLookupFromValue(result),
							parentEntityId,
							parentClassName);
						return result;
					}
				}
			}

			rPackingPlan.initState = ContainerPacking::SPackingPlan::EInitializationState::Initialized;
			return ECargoPackingResult::Success;
		}

		return result;
	}

	ECargoPackingResult InitializePackingPlanFromGridAndOccupancyVec(
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const std::vector<SGridCapacityAndOccupancy>& rGridData,
		ContainerPacking::SPackingPlan& rPackingPlan,
		EPackingPlanInitFlags initFlags)
	{
		return InitializePackingPlan_Impl(
			parentEntityId,
			pParentClass,
			initFlags,
			rPackingPlan,
			[parentEntityId, &rGridData](
				const char* parentClassName,
				std::vector<std::pair<CryGUID, ContainerPacking::SItem>, TempAllocator<std::pair<CryGUID, ContainerPacking::SItem>>>& cachedCargoEntries,
				SPackingPlan& rPackingPlan) -> ECargoPackingResult
			{
				rPackingPlan.containers.reserve(rGridData.size());
				const IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();

				for (const SGridCapacityAndOccupancy& rGrid : rGridData)
				{
					const IEntityClass* pGridClass = pClassRegistry->FindClass(rGrid.cargoGridClass);
					if (pGridClass == nullptr)
					{
						CIG_TRACE_ERROR(
							{ ETraceTag::Cargo },
							"Cargo grid class guid [$$] does not map to a valid entity class! Failed for parent with the entity id [$$] of the entity class [$$]",
							rGrid.cargoGridClass,
							parentEntityId,
							parentClassName);
						return ECargoPackingResult::CargoGridClassInvalid;
					}

					const SInventoryContainerComponentParams* pInventoryContainerParams = pGridClass->GetComponentParams<SInventoryContainerComponentParams>(IInventoryContainerComponent::GetClassComponentId());
					if (pInventoryContainerParams == nullptr)
					{
						CIG_TRACE_ERROR(
							{ ETraceTag::Cargo },
							"Cargo grid class [$$] does not have the Inventory Container Component! Failed for parent with the entity id [$$] of the entity class [$$]",
							pGridClass->GetName(),
							parentEntityId,
							parentClassName);
						return ECargoPackingResult::CargoGridClassInvalid;
					}

					ECargoPackingResult createGridResult = CreateCargoGridEntry(
						parentEntityId,
						parentClassName,
						rGrid.cargoGridId,
						pGridClass,
						pInventoryContainerParams,
						rGrid.occupancy_Effective,
						rGrid.capacity,
						rGrid.containerEntries.size(),
						rGrid.occlusions,
						rPackingPlan);
					if (createGridResult != ECargoPackingResult::Success)
					{
						return createGridResult;
					}

					CRY_ASSERT(rPackingPlan.containers.size() > 0);
					ContainerPacking::SContainer& rContainer = rPackingPlan.containers.back();
					for (const SInventoryContainerManagerEntry& rEntry : rGrid.containerEntries)
					{
						const Vec3_tpl<uint64> itemDimensionsQcu = ContainerPacking::Vec3ToVec3qcu(rEntry.itemDimensions);
						const ECargoPackingResult entryResult = CacheAndCreateContainerEntry(
							pClassRegistry,
							parentEntityId,
							parentClassName,
							rEntry.itemGEID,
							rEntry.itemClassGUID,
							rEntry.ownerGEID,
							itemDimensionsQcu,
							rEntry.rank,
							rContainer,
							cachedCargoEntries);
						if (entryResult != ECargoPackingResult::Success)
						{
							return entryResult;
						}
					}
				}

				CRY_ASSERT(rPackingPlan.containers.size() == rGridData.size());
				return ECargoPackingResult::Success;
			});
	}

	ECargoPackingResult InitializePackingPlan(
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const EntityId containerEntityId,
		const IEntityClass* pContainerClass,
		const SInventoryOpenContainerTypeDef* pOpenContainerParams,
		const SCargoAmount occupancy,
		const std::vector<SInventoryContainerGridItem>& rGridItems,
		ContainerPacking::SPackingPlan& rPackingPlan)
	{
		const SInventoryContainerComponentParams* pInventoryContainerParams = pContainerClass->GetComponentParams<SInventoryContainerComponentParams>(IInventoryContainerComponent::GetClassComponentId());
		if (pInventoryContainerParams == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Container class [$$] does not have the Inventory Container Component!",
				pContainerClass->GetName());
			return ECargoPackingResult::CargoGridClassInvalid;
		}

		const DataCoreRecordRef<SInventoryContainerDef> containerParams = pInventoryContainerParams->m_containerParams;
		if (containerParams == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Container class [$$] does not have an Inventory Container params record!",
				pContainerClass->GetName());
			return ECargoPackingResult::CargoGridClassInvalid;
		}

		return InitializePackingPlan_Impl(
			parentEntityId,
			pParentClass,
			ePIF_GenerateFreeSpaces,
			rPackingPlan,
			[parentEntityId, containerEntityId, pContainerClass, pInventoryContainerParams, containerParams, occupancy, &rGridItems](
				const char* parentClassName,
				std::vector<std::pair<CryGUID, ContainerPacking::SItem>, TempAllocator<std::pair<CryGUID, ContainerPacking::SItem>>>& cachedCargoEntries,
				SPackingPlan& rPackingPlan) -> ECargoPackingResult
			{
				rPackingPlan.containers.reserve(1);
				const SCargoAmount capacity(SMicroCargoUnit(containerParams->capacity.GetMicroCargoUnits()));
				const std::vector<SGridBox> emptyOcclusions;

				const ECargoPackingResult gridResult = CreateCargoGridEntry(
					parentEntityId,
					parentClassName,
					containerEntityId,
					pContainerClass,
					pInventoryContainerParams,
					occupancy,
					capacity,
					rGridItems.size(),
					emptyOcclusions,
					rPackingPlan);
				if (gridResult != ECargoPackingResult::Success)
				{
					return gridResult;
				}

				CRY_ASSERT(rPackingPlan.containers.size() > 0);
				ContainerPacking::SContainer& rContainer = rPackingPlan.containers.back();

				for (const SInventoryContainerGridItem& rGridItem : rGridItems)
				{
					Vec3_tpl<uint64> itemDimensionsQCU(ZERO);
					InventoryUtils::GetGridAlignedItemDimensions(rGridItem.classGUID, itemDimensionsQCU);
					CacheAndCreateContainerEntry(
						pClassRegistry,
						parentEntityId,
						parentClassName,
						rGridItem.itemGEID,
						rGridItem.classGUID,
						rGridItem.legalOwnerGEID,
						itemDimensionsQCU,
						rGridItem.rank,
						rContainer,
						cachedCargoEntries);
				}

				return ECargoPackingResult::Success;
			});
	}

	ECargoPackingResult GeneratePackedResourceRequests(
		const EntityId legalOwnerId,
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const std::vector<SGridCapacityAndOccupancy>& rGridData,
		const std::vector<ICargoSystem::SResourceQuantityEntry>& rAddedResources,
		EResourcePackingFlags optionalFlags,
		ContainerPacking::SPackingPlan& rPackingPlan)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		CRY_ASSERT(rPackingPlan.initState == SPackingPlan::EInitializationState::Uninitialized);
		CRY_ASSERT(rPackingPlan.containers.empty());

		static const SResourceTypeDefaultCargoContainers* s_pDefaultCrates = gEnv->pGame->GetIShopManager()->GetDefaultCrates();
		const char* parentClassName = pParentClass ? pParentClass->GetName() : "(unknown)";

		if (s_pDefaultCrates == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Default crates data not found in GlobalShopCommodityData! This record is required to facilitate resource creation. Failed for parent with the entity id [$$] of the entity class [$$]",
				parentEntityId,
				parentClassName);
			return ECargoPackingResult::MissingGlobalCommodityData;
		}

		ECargoPackingResult initResult = InitializePackingPlanFromGridAndOccupancyVec(parentEntityId, pParentClass, rGridData, rPackingPlan, ePIF_GenerateFreeSpaces);
		if (rPackingPlan.initState != ContainerPacking::SPackingPlan::EInitializationState::Initialized || initResult != ECargoPackingResult::Success)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Packing plan initialization failed for the reason [$$]! Failed for parent with the entity id [$$] of the entity class [$$]",
				SerializedMetaDataEnumLookupFromValue(initResult),
				parentEntityId,
				parentClassName);
			return initResult;
		}

		std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> pendingEntries;
		pendingEntries.reserve(1);

		TResourceValueMap resourceValueMap;
		resourceValueMap.reserve(1);

		const IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();

		uint8 maxBoxType = static_cast<uint8>(ContainerPacking::EBoxSCUSize::None);
		for (const ContainerPacking::SContainer& rContainer : rPackingPlan.containers)
		{
			uint8 fitBoxType = static_cast<uint8>(ContainerPacking::EBoxSCUSize::None);
			for (uint8 boxType = static_cast<uint8>(ContainerPacking::EBoxSCUSize::ThirtyTwoSCU);
				boxType > static_cast<uint8>(ContainerPacking::EBoxSCUSize::None);
				--boxType)
			{
				const Vec3_tpl<uint64> boxTypeSize = ContainerPacking::s_boxQCUSizes[boxType];
				CRY_ASSERT(boxTypeSize.IsValid() && boxTypeSize.GetVolume() > 0);

				bool bFits = false;
				for (uint8 orientationIdx = 0; orientationIdx < 2; ++orientationIdx)
				{
					Vec3_tpl<uint64> orientedSize(ZERO);
					if (orientationIdx == 0)
					{
						orientedSize = boxTypeSize;
					}
					else
					{
						orientedSize = Vec3_tpl<uint64>(boxTypeSize.y, boxTypeSize.x, boxTypeSize.z);
					}

					if (orientedSize.x <= rContainer.largestBoxDimensionFit.x &&
						orientedSize.y <= rContainer.largestBoxDimensionFit.y &&
						orientedSize.z <= rContainer.largestBoxDimensionFit.z)
					{
						bFits = true;
						break;
					}
				}

				if (bFits)
				{
					fitBoxType = boxType;
					break;
				}
			}

			if (fitBoxType > maxBoxType)
			{
				maxBoxType = fitBoxType;
			}
		}

		ECargoPackingResult finalResult = ECargoPackingResult::Success;

		for (const ICargoSystem::SResourceQuantityEntry& rResourceEntry : rAddedResources)
		{
			CRY_ASSERT(s_pDefaultCrates != nullptr);
			DataCoreRecordRef<SResourceType> resourceParams(rResourceEntry.resourceInstance.m_resource);
			CRY_ASSERT(resourceParams != nullptr);

			const SResourceTypeDefaultCargoContainers* pCrates = resourceParams->defaultCargoContainers.get();
			if (pCrates == nullptr)
			{
				pCrates = s_pDefaultCrates;
				CRY_ASSERT(pCrates != nullptr);
			}

			const CryGUID oneSCUGuid = pCrates->oneSCU.GetGUID();
			const IEntityClass* pOneSCUClass = pClassRegistry->FindClass(oneSCUGuid);
			if (pOneSCUClass == nullptr)
			{
				CIG_TRACE_ERROR(
					{ ETraceTag::Cargo },
					"Resource packing found an invalid resource crate class from GUID [$$] Failed for parent with the entity id [$$] of the entity class [$$]",
					oneSCUGuid,
					parentEntityId,
					parentClassName);
				return ECargoPackingResult::InvalidResourceCrateClass;
			}

			const SCargoGridOccupantProperties* pOccupantProps = InventoryUtils::GetGridOccupantProperties(pOneSCUClass);
			const uint8 supportedFaceUpFlags = static_cast<uint8>(
				(pOccupantProps->Top.faceUpwardAllowed ? (1u << 0) : 0u) |
				(pOccupantProps->Bottom.faceUpwardAllowed ? (1u << 1) : 0u) |
				(pOccupantProps->Front.faceUpwardAllowed ? (1u << 2) : 0u) |
				(pOccupantProps->Back.faceUpwardAllowed ? (1u << 3) : 0u) |
				(pOccupantProps->Right.faceUpwardAllowed ? (1u << 4) : 0u) |
				(pOccupantProps->Left.faceUpwardAllowed ? (1u << 5) : 0u));
			CRY_ASSERT(supportedFaceUpFlags > 0);
			CRY_ASSERT(supportedFaceUpFlags < (1 << (uint8(EPackingFace::NumFaces))));

			const uint32 maskStride = static_cast<uint32>(ECargoFaceStackingSupport::COUNT);
			const uint32 stackingSupportFlagsPerFace =
				((1u << static_cast<uint32>(pOccupantProps->Top.stackingSupport)) << (0u * maskStride)) |
				((1u << static_cast<uint32>(pOccupantProps->Bottom.stackingSupport)) << (1u * maskStride)) |
				((1u << static_cast<uint32>(pOccupantProps->Front.stackingSupport)) << (2u * maskStride)) |
				((1u << static_cast<uint32>(pOccupantProps->Back.stackingSupport)) << (3u * maskStride)) |
				((1u << static_cast<uint32>(pOccupantProps->Right.stackingSupport)) << (4u * maskStride)) |
				((1u << static_cast<uint32>(pOccupantProps->Left.stackingSupport)) << (5u * maskStride));
			CRY_ASSERT(stackingSupportFlagsPerFace < ((1 << (uint32(ECargoFaceStackingSupport::COUNT))) << (uint32(EPackingFace::NumFaces) * maskStride)));

			pendingEntries.clear();
			const SGridBox sentinelBox(Vec3_tpl<uint64>(static_cast<uint64>(-2)), Vec3_tpl<uint64>(ZERO));
			CigFunction<void(SEntityCreationParams&, std::shared_ptr<IEntitySnapshot>&)> emptyCallback;
			pendingEntries.emplace_back(
				legalOwnerId,
				0,
				emptyCallback,
				nullptr,
				INVALID_ENTITYID,
				sentinelBox,
				SCompressedYPRu8(0),
				ContainerPacking::EPackingFace::Top,
				supportedFaceUpFlags,
				stackingSupportFlagsPerFace);

			int64 remainingMicroSCU = rResourceEntry.quantity.GetMicroCargoUnits();
			constexpr int8 PartialFillCase = 0;
			for (int8 boxType = static_cast<int8>(maxBoxType); boxType >= PartialFillCase; --boxType)
			{
				CRY_ASSERT(boxType >= int8(PartialFillCase) && boxType < int8(EBoxSCUSize::NumBoxSCUSizes));
				CRY_ASSERT(remainingMicroSCU >= 0);
				if (remainingMicroSCU == 0)
				{
					break;
				}

				const bool isPartialFillCase = (boxType == PartialFillCase);
				int64 boxVolumeMicroSCU = ContainerPacking::s_boxVolumesMicroSCU[boxType];
				if (remainingMicroSCU < boxVolumeMicroSCU)
				{
					continue;
				}

				CryGUID resourceCrateGUID = CryGUID::Null();
				switch (static_cast<ContainerPacking::EBoxSCUSize>(boxType))
				{
				case ContainerPacking::EBoxSCUSize::None:
				case ContainerPacking::EBoxSCUSize::OneSCU:
					resourceCrateGUID = pCrates->oneSCU.GetGUID();
					break;
				case ContainerPacking::EBoxSCUSize::TwoSCU:
					resourceCrateGUID = pCrates->twoSCU.GetGUID();
					break;
				case ContainerPacking::EBoxSCUSize::FourSCU:
					resourceCrateGUID = pCrates->fourSCU.GetGUID();
					break;
				case ContainerPacking::EBoxSCUSize::EightSCU:
					resourceCrateGUID = pCrates->eightSCU.GetGUID();
					break;
				case ContainerPacking::EBoxSCUSize::SixteenSCU:
					resourceCrateGUID = pCrates->sixteenSCU.GetGUID();
					break;
				case ContainerPacking::EBoxSCUSize::TwentyFourSCU:
					resourceCrateGUID = pCrates->twentyFourSCU.GetGUID();
					break;
				case ContainerPacking::EBoxSCUSize::ThirtyTwoSCU:
					resourceCrateGUID = pCrates->thirtyTwoSCU.GetGUID();
					break;
				default:
					CRY_ASSERT_MESSAGE(false, "UNKNOWN boxType!?");
					break;
				}

				const IEntityClass* pCrateClass = pClassRegistry->FindClass(resourceCrateGUID);
				if (pCrateClass == nullptr)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"Resource packing found an invalid resource crate class from GUID [$$] Failed for parent with the entity id [$$] of the entity class [$$]",
						resourceCrateGUID,
						parentEntityId,
						parentClassName);
					return ECargoPackingResult::InvalidResourceCrateClass;
				}

				const SResourceContainerParams* pResourceContainerParams = pCrateClass->GetComponentParams<SResourceContainerParams>(IEntityComponentResourceContainer::GetClassComponentId());
				bool bIsImmutable = false;
				if (pResourceContainerParams == nullptr)
				{
					CIG_DATA_ASSERT(pCrateClass->GetName(), DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), pResourceContainerParams != nullptr, "Cargo container class doesn't have resource container params!");
				}
				else
				{
					const EResourceContainerMutabilityLevel mutabilityLevel = pResourceContainerParams->legacyImmutable
						? EResourceContainerMutabilityLevel::Immutable
						: pResourceContainerParams->mutabilityLevel;
					bIsImmutable = (mutabilityLevel == EResourceContainerMutabilityLevel::Immutable);
					if (pResourceContainerParams->defaultComposition.empty())
					{
						CIG_DATA_ASSERT(pCrateClass->GetName(), DevTeam::GetFromSubsystem(PROFILE_GAME_CARGO), !pResourceContainerParams->defaultComposition.empty(), "Cargo container class is marked immutable but has no default composition!");
					}
				}

				if (isPartialFillCase && bIsImmutable)
				{
					finalResult = ECargoPackingResult::BoxesCantFit;
					break;
				}

				const int64 packedMicroSCU = isPartialFillCase ? remainingMicroSCU : boxVolumeMicroSCU;
				CRY_ASSERT(packedMicroSCU > 0);

				ContainerPacking::SItem& rPendingEntry = pendingEntries.back();
				rPendingEntry.creationRequest.ownerId = legalOwnerId;
				const int64 requestedQuantity = remainingMicroSCU / packedMicroSCU;
				rPendingEntry.creationRequest.quantity = static_cast<int32>(requestedQuantity);
				rPendingEntry.pEntityClass = pCrateClass;
				rPendingEntry.gridBox = isPartialFillCase
					? s_gridBoxBySCUSize[static_cast<size_t>(ContainerPacking::EBoxSCUSize::OneSCU)]
					: s_gridBoxBySCUSize[static_cast<size_t>(boxType)];
				CRY_ASSERT(rPendingEntry.gridBox.IsValid());

				resourceValueMap.clear();
				if ((optionalFlags & eRPF_ForceResourceMapGeneration) != 0 || !bIsImmutable)
				{
					resourceValueMap.Set(rResourceEntry.resourceInstance, packedMicroSCU);
					rPendingEntry.creationRequest.createParamsCB = [resourceValueMap](SEntityCreationParams&, std::shared_ptr<IEntitySnapshot>& rSnapshot)
					{
						SResourceCrcState crcState(resourceValueMap, SResourceValueState::EVersion::INIT);
						rSnapshot->Set(
							"rsrccntr.map",
							static_cast<ESerializedVariableFilterFlags>(eSVF_Type_Network | eSVF_Type_Persistence | eSVF_Type_LTPBacked),
							crcState);
					};
				}
				rPendingEntry.resourceValueMap = resourceValueMap;

				const ECargoPackingResult packResult = GenerateCargoPackingPlan(pendingEntries, rPackingPlan);
				if (packResult != ECargoPackingResult::Success && packResult != ECargoPackingResult::BoxesCantFit)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"packing failed for the reason [$$]! Failed for parent with the entity id [$$] of the entity class [$$]",
						SerializedMetaDataEnumLookupFromValue(packResult),
						parentEntityId,
						parentClassName);
					return packResult;
				}

				for (const ContainerPacking::SContainer& rCargoGridData : rPackingPlan.containers)
				{
					CRY_ASSERT(rCargoGridData.numEntriesBeforePacking <= rCargoGridData.items.size());
				}

				const int64 volumePackedMicroSCU = packedMicroSCU * (requestedQuantity - rPendingEntry.creationRequest.quantity);
				CRY_ASSERT(volumePackedMicroSCU <= remainingMicroSCU);
				remainingMicroSCU -= volumePackedMicroSCU;
				CRY_ASSERT(!isPartialFillCase || remainingMicroSCU == 0);
			}

			if (remainingMicroSCU != 0)
			{
				finalResult = ECargoPackingResult::BoxesCantFit;
			}
		}

		if (finalResult != ECargoPackingResult::Success)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"packing failed for the reason [$$]! Failed for parent with the entity id [$$] of the entity class [$$]",
				SerializedMetaDataEnumLookupFromValue(finalResult),
				parentEntityId,
				parentClassName);
		}

		return finalResult;
	}

	ECargoPackingResult GenerateUnpackedResourceRequests(
		const EntityId parentEntityId,
		const IEntityClass* pParentClass,
		const std::vector<SGridCapacityAndOccupancy>& rGridData,
		const TEntityResourceMaps& rEntityResourceMaps,
		std::vector<ICargoSystem::SSellingResourceQuantityEntry>&& rrRemovedResources,
		ContainerPacking::SUnpackingPlan& rUnpackingPlan)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		const char* parentClassName = pParentClass ? pParentClass->GetName() : "(unknown)";

		const ECargoPackingResult initResult = InitializePackingPlanFromGridAndOccupancyVec(
			parentEntityId,
			pParentClass,
			rGridData,
			rUnpackingPlan.repackingPlan,
			ePIF_None);
		if (initResult == ECargoPackingResult::Success)
		{
			SortUnpackingPlanContainersItems(rUnpackingPlan);
		}

		if (rUnpackingPlan.repackingPlan.initState != ContainerPacking::SPackingPlan::EInitializationState::Initialized || initResult != ECargoPackingResult::Success)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Resource unpacking plan initialization failed for the reason [$$]! Failed for parent with the entity id [$$] of the entity class [$$]",
				SerializedMetaDataEnumLookupFromValue(initResult),
				parentEntityId,
				parentClassName);
			return initResult;
		}

		std::map<CryGUID, std::pair<ContainerPacking::SItem*, SCargoAmount>, std::less<CryGUID>, TempAllocator<std::pair<const CryGUID, std::pair<ContainerPacking::SItem*, SCargoAmount>>>> pendingSplits;
		std::vector<ContainerPacking::SContainer*, TempAllocator<ContainerPacking::SContainer*>> sortedCargoGrids;
		sortedCargoGrids.reserve(rUnpackingPlan.repackingPlan.containers.size());
		for (ContainerPacking::SContainer& rContainer : rUnpackingPlan.repackingPlan.containers)
		{
			sortedCargoGrids.push_back(&rContainer);
		}

		std::sort(
			sortedCargoGrids.begin(),
			sortedCargoGrids.end(),
			[](const ContainerPacking::SContainer* pGridA, const ContainerPacking::SContainer* pGridB)
			{
				return pGridA->GetEffectiveOccupancy().qcu < pGridB->GetEffectiveOccupancy().qcu;
			});

		for (size_t gridIdx = 0; gridIdx < sortedCargoGrids.size() && !rrRemovedResources.empty(); ++gridIdx)
		{
			ContainerPacking::SContainer* pContainer = sortedCargoGrids[gridIdx];
			for (std::vector<ContainerPacking::SItem>::reverse_iterator itemIt = pContainer->items.rbegin();
				itemIt != pContainer->items.rend() && !rrRemovedResources.empty();
				++itemIt)
			{
				ContainerPacking::SItem& rEntry = *itemIt;
				const TEntityResourceMaps::const_iterator entityMapIt = rEntityResourceMaps.find(rEntry.entityId);
				if (entityMapIt == rEntityResourceMaps.end())
				{
					continue;
				}

				const TResourceValueMap& rResourceMap = entityMapIt->second;
				for (std::vector<ICargoSystem::SSellingResourceQuantityEntry>::iterator removeIt = rrRemovedResources.begin();
					removeIt != rrRemovedResources.end();
					++removeIt)
				{
					SResourceWithQuality<CryGUID> resourceKey(removeIt->resourceClassGUID);
					const TResourceValueMap::const_iterator valueIt = rResourceMap.find(resourceKey);
					if (valueIt == rResourceMap.end())
					{
						continue;
					}

					if (removeIt->legalOwnerId != rEntry.creationRequest.ownerId)
					{
						continue;
					}

					const SCargoAmount scu(SMicroCargoUnit(valueIt->second));
					if (scu.GetMicroCargoUnits() == 0)
					{
						continue;
					}

					const std::map<CryGUID, std::pair<ContainerPacking::SItem*, SCargoAmount>, std::less<CryGUID>, TempAllocator<std::pair<const CryGUID, std::pair<ContainerPacking::SItem*, SCargoAmount>>>>::iterator splitIt = pendingSplits.find(removeIt->resourceClassGUID);
					if (scu > removeIt->quantity)
					{
						if (splitIt == pendingSplits.end())
						{
							pendingSplits.emplace(removeIt->resourceClassGUID, std::pair<ContainerPacking::SItem*, SCargoAmount>(&rEntry, scu));
						}
					}
					else
					{
						rEntry.creationRequest.quantity = ContainerPacking::SUnpackingPlan::kMarkedUnpacked;
						rEntry.creationRequest.updateContext.m_associatedEntityId = pContainer->containerId;
						removeIt->quantity -= scu;
						if (removeIt->quantity == SCargoAmount())
						{
							rrRemovedResources.erase(removeIt);
							if (splitIt != pendingSplits.end())
							{
								pendingSplits.erase(splitIt);
							}
						}
					}
					break;
				}
			}
		}

		while (!rrRemovedResources.empty())
		{
			ICargoSystem::SSellingResourceQuantityEntry& rResourceForRemoval = rrRemovedResources.back();
			CRY_ASSERT(rResourceForRemoval.quantity > 0);

			const std::map<CryGUID, std::pair<ContainerPacking::SItem*, SCargoAmount>, std::less<CryGUID>, TempAllocator<std::pair<const CryGUID, std::pair<ContainerPacking::SItem*, SCargoAmount>>>>::iterator splitIt = pendingSplits.find(rResourceForRemoval.resourceClassGUID);
			if (splitIt == pendingSplits.end())
			{
				CIG_TRACE_ERROR(
					{ ETraceTag::Cargo },
					"Resource unpacking plan failed to find the required resources[$$]! Failed for parent with the entity id [$$] of the entity class [$$]",
					SerializedMetaDataEnumLookupFromValue(initResult),
					parentEntityId,
					parentClassName);
				return ECargoPackingResult::ResourcesNotFound;
			}

			std::pair<ContainerPacking::SItem*, SCargoAmount>& pendingSplit = splitIt->second;
			CRY_ASSERT(splitIt->second.first);
			CRY_ASSERT(pendingSplit.second > rResourceForRemoval.quantity);

			const SCargoAmount difference = pendingSplit.second - rResourceForRemoval.quantity;
			pendingSplit.first->resourceValueMap.clear();
			pendingSplit.first->resourceValueMap.Set(SResourceWithQuality<CryGUID>(rResourceForRemoval.resourceClassGUID), difference.GetMicroCargoUnits());
			pendingSplit.first->creationRequest.quantity = ContainerPacking::SUnpackingPlan::kMarkedSplit;

			rrRemovedResources.pop_back();
			pendingSplits.erase(splitIt);
		}

		return GenerateCargoUnpackingPlan(rUnpackingPlan);
	}

	static uint8 CountSetBits24(uint32 mask)
	{
		uint8 count = 0;
		while (mask != 0)
		{
			count += static_cast<uint8>(mask & 1u);
			mask >>= 1;
		}
		return count;
	}

	ECargoPackingResult GenerateCargoPackingPlan(
		std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>>& pendingEntries,
		ContainerPacking::SPackingPlan& rPackingPlan)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		CRY_ASSERT(rPackingPlan.initState == SPackingPlan::EInitializationState::Initialized);
		CRY_ASSERT(ValidateCargoGrids(rPackingPlan.containers, DEFAULT_VALIDATION));

		std::vector<size_t, TempAllocator<size_t>> numEntriesByGridBeforePackingPass;
		numEntriesByGridBeforePackingPass.reserve(rPackingPlan.containers.size());
		std::vector<ContainerPacking::SContainer*, TempAllocator<ContainerPacking::SContainer*>> containers;
		containers.reserve(rPackingPlan.containers.size());
		for (ContainerPacking::SContainer& rContainer : rPackingPlan.containers)
		{
			numEntriesByGridBeforePackingPass.push_back(rContainer.items.size());
			containers.push_back(&rContainer);
		}

		std::sort(
			pendingEntries.begin(),
			pendingEntries.end(),
			[](const ContainerPacking::SItem& rEntryA, const ContainerPacking::SItem& rEntryB) -> bool
			{
				CRY_ASSERT(rEntryA.pEntityClass);
				CRY_ASSERT(rEntryB.pEntityClass);
				if (rEntryA.pEntityClass == rEntryB.pEntityClass)
				{
					return false;
				}

				constexpr uint32 kStackNoneBitMask = 0x24924u;
				constexpr uint32 kStackSelfBitMask = 0x12492u;
				const uint32 stackNoneA = rEntryA.stackingSupportFlagsPerFace & kStackNoneBitMask;
				const uint32 stackNoneB = rEntryB.stackingSupportFlagsPerFace & kStackNoneBitMask;
				if ((stackNoneA == 0) != (stackNoneB == 0))
				{
					return stackNoneA == 0;
				}

				const uint64 volA = rEntryA.gridBox.GetVolume();
				const uint64 volB = rEntryB.gridBox.GetVolume();
				if (volA != volB)
				{
					return volA > volB;
				}

				const Vec3_tpl<uint64> sizeA = rEntryA.gridBox.GetSize();
				const Vec3_tpl<uint64> sizeB = rEntryB.gridBox.GetSize();
				const uint64 maxDimA = std::max(sizeA.x, std::max(sizeA.y, sizeA.z));
				const uint64 maxDimB = std::max(sizeB.x, std::max(sizeB.y, sizeB.z));
				if (maxDimA != maxDimB)
				{
					return maxDimA > maxDimB;
				}

				if (sizeA.x != sizeB.x)
				{
					return sizeA.x > sizeB.x;
				}
				if (sizeA.y != sizeB.y)
				{
					return sizeA.y > sizeB.y;
				}
				if (sizeA.z != sizeB.z)
				{
					return sizeA.z > sizeB.z;
				}

				if (rEntryA.stackingSupportFlagsPerFace != rEntryB.stackingSupportFlagsPerFace)
				{
					const uint8 stackNoneCountA = CountSetBits24(stackNoneA);
					const uint8 stackNoneCountB = CountSetBits24(stackNoneB);
					if (stackNoneCountA != stackNoneCountB)
					{
						return stackNoneCountA < stackNoneCountB;
					}

					const uint8 stackSelfCountA = CountSetBits24(rEntryA.stackingSupportFlagsPerFace & kStackSelfBitMask);
					const uint8 stackSelfCountB = CountSetBits24(rEntryB.stackingSupportFlagsPerFace & kStackSelfBitMask);
					if (stackSelfCountA != stackSelfCountB)
					{
						return stackSelfCountA < stackSelfCountB;
					}
				}

				if (rEntryA.supportedFaceUpFlags != rEntryB.supportedFaceUpFlags)
				{
					return rEntryA.supportedFaceUpFlags > rEntryB.supportedFaceUpFlags;
				}

				return rEntryA.pEntityClass > rEntryB.pEntityClass;
			});

		uint64 numCargoEntriesTotal = 0;
		for (const ContainerPacking::SItem& rCargoEntry : pendingEntries)
		{
			CRY_ASSERT(rCargoEntry.creationRequest.quantity > 0);
			numCargoEntriesTotal += static_cast<uint64>(rCargoEntry.creationRequest.quantity);
		}

		CRY_ASSERT(!pendingEntries.empty());
		CRY_ASSERT(!containers.empty());

		uint64 numCargoEntriesHandled = 0;
		ECargoPackingResult overallPackingResult = ECargoPackingResult::Success;

		for (size_t i = 0; i < pendingEntries.size(); )
		{
			const ContainerPacking::SItem& rCargoEntry = pendingEntries[i];
			CRY_ASSERT(rCargoEntry.creationRequest.quantity > 0);
			CRY_ASSERT(rCargoEntry.pEntityClass);
			CRY_ASSERT(rCargoEntry.upwardFace < EPackingFace::NumFaces);
			CRY_ASSERT(rCargoEntry.supportedFaceUpFlags > 0);
			CRY_ASSERT(rCargoEntry.supportedFaceUpFlags < (1 << (uint8(EPackingFace::NumFaces))));
			CRY_ASSERT(rCargoEntry.stackingSupportFlagsPerFace > 0);
			CRY_ASSERT(rCargoEntry.stackingSupportFlagsPerFace < ((1 << (uint32(ECargoFaceStackingSupport::COUNT))) << (uint32(EPackingFace::NumFaces) * uint32(ECargoFaceStackingSupport::COUNT))));
			CRY_ASSERT(rCargoEntry.gridBox.IsValid());

			const Vec3_tpl<uint64> boxTypeSize = rCargoEntry.gridBox.GetSize();
			size_t startBoxTypeCursor = i;
			size_t endBoxTypeCursor = i;
			uint64 numBoxesInBoxType = static_cast<uint64>(rCargoEntry.creationRequest.quantity);

			while (endBoxTypeCursor + 1 < pendingEntries.size())
			{
				const ContainerPacking::SItem& rNextEntry = pendingEntries[endBoxTypeCursor + 1];
				if (rNextEntry.pEntityClass != rCargoEntry.pEntityClass ||
					rNextEntry.gridBox.GetSize() != boxTypeSize ||
					rNextEntry.supportedFaceUpFlags != rCargoEntry.supportedFaceUpFlags ||
					rNextEntry.stackingSupportFlagsPerFace != rCargoEntry.stackingSupportFlagsPerFace)
				{
					break;
				}
				++endBoxTypeCursor;
				numBoxesInBoxType += static_cast<uint64>(rNextEntry.creationRequest.quantity);
			}

			CRY_ASSERT(endBoxTypeCursor >= i);
			const bool bPreferLowZ = ((rCargoEntry.stackingSupportFlagsPerFace & 0x24924u) == 0);

			while (numBoxesInBoxType > 0)
			{
				const size_t cursor = startBoxTypeCursor;
				CRY_ASSERT(pendingEntries[cursor].creationRequest.quantity > 0);

				std::sort(
					containers.begin(),
					containers.end(),
					[](const ContainerPacking::SContainer* pGridA, const ContainerPacking::SContainer* pGridB) -> bool
					{
						const uint64 availA = pGridA->GetAvailableCapacity();
						const uint64 availB = pGridB->GetAvailableCapacity();
						if (availA != availB)
						{
							return availA > availB;
						}

						const size_t freeCountA = pGridA->availableFreeSpaces.size();
						const size_t freeCountB = pGridB->availableFreeSpaces.size();
						if (freeCountA != freeCountB)
						{
							return freeCountA > freeCountB;
						}

						const uint64 maxDimA = std::max(pGridA->size.x, std::max(pGridA->size.y, pGridA->size.z));
						const uint64 maxDimB = std::max(pGridB->size.x, std::max(pGridB->size.y, pGridB->size.z));
						return maxDimA > maxDimB;
					});

				ContainerPacking::SContainer* pTargetCargoGrid = nullptr;
				size_t targetFreeSpaceIndex = static_cast<size_t>(-1);
				uint64 bestFitNumBoxes = 0;
				Vec3_tpl<uint64> bestFitBlockSize(ZERO);
				Vec3_tpl<uint64> bestFitRotatedBoxTypeSize(ZERO);
				EPackingOrientation bestFitOrientation = static_cast<EPackingOrientation>(0);
				uint32 bestFitStackingSupportFlags = 0;

				for (ContainerPacking::SContainer* pCandidateGrid : containers)
				{
					if (pCandidateGrid->GetAvailableCapacity() < boxTypeSize.GetVolume() || pCandidateGrid->availableFreeSpaces.empty())
					{
						continue;
					}

					std::sort(
						pCandidateGrid->availableFreeSpaces.begin(),
						pCandidateGrid->availableFreeSpaces.end(),
						[bPreferLowZ](const ContainerPacking::SFreeSpace& rFreeSpaceA, const ContainerPacking::SFreeSpace& rFreeSpaceB) -> bool
						{
							const bool bSelfA = (rFreeSpaceA.pSelfStackClass != nullptr);
							const bool bSelfB = (rFreeSpaceB.pSelfStackClass != nullptr);
							if (bSelfA != bSelfB)
							{
								return bSelfA;
							}

							if (rFreeSpaceA.gridBox.min.z != rFreeSpaceB.gridBox.min.z)
							{
								return bPreferLowZ
									? (rFreeSpaceA.gridBox.min.z < rFreeSpaceB.gridBox.min.z)
									: (rFreeSpaceA.gridBox.min.z > rFreeSpaceB.gridBox.min.z);
							}

							const uint64 volA = rFreeSpaceA.gridBox.GetVolume();
							const uint64 volB = rFreeSpaceB.gridBox.GetVolume();
							if (volA != volB)
							{
								return volA < volB;
							}

							if (rFreeSpaceA.gridBox.min.y != rFreeSpaceB.gridBox.min.y)
							{
								return rFreeSpaceA.gridBox.min.y < rFreeSpaceB.gridBox.min.y;
							}

							CRY_ASSERT(rFreeSpaceA.gridBox.min.x != rFreeSpaceB.gridBox.min.x);
							return rFreeSpaceA.gridBox.min.x < rFreeSpaceB.gridBox.min.x;
						});

					for (size_t fsIdx = 0; fsIdx < pCandidateGrid->availableFreeSpaces.size(); ++fsIdx)
					{
						const ContainerPacking::SFreeSpace& rFreeSpace = pCandidateGrid->availableFreeSpaces[fsIdx];
						if (rFreeSpace.pSelfStackClass != nullptr && rFreeSpace.pSelfStackClass != rCargoEntry.pEntityClass)
						{
							continue;
						}

						const Vec3_tpl<uint64> freeSpaceSize = rFreeSpace.gridBox.GetSize();
						if (freeSpaceSize.GetVolume() < boxTypeSize.GetVolume())
						{
							continue;
						}

						CRY_ASSERT(bestFitNumBoxes == 0);
						CRY_ASSERT(bestFitRotatedBoxTypeSize.IsZero());

						ContainerPacking::ForEachSupportedOrientation(
							rCargoEntry,
							[&freeSpaceSize, &rCargoEntry, &rFreeSpace, &bestFitNumBoxes, &bestFitBlockSize, &bestFitOrientation, &bestFitRotatedBoxTypeSize, &bestFitStackingSupportFlags](
								EPackingOrientation orientation,
								const Vec3_tpl<uint64>& rRotatedSize) -> EOrientationActionForEach
							{
								if (freeSpaceSize.x < rRotatedSize.x || freeSpaceSize.y < rRotatedSize.y || freeSpaceSize.z < rRotatedSize.z)
								{
									return EOrientationActionForEach::Continue;
								}

								const uint32 stackingShift = 3u * static_cast<uint32>(s_upwardFacePerOrienation[static_cast<size_t>(orientation)]);
								const uint32 faceStackFlags = (rCargoEntry.stackingSupportFlagsPerFace >> stackingShift) & 7u;
								CRY_ASSERT(rFreeSpace.pSelfStackClass == nullptr || ((rCargoEntry.stackingSupportFlagsPerFace >> stackingShift) & TStackingSupportFlagsPerFace(ECargoFaceStackingSupport::StackSelf)));

								const uint64 countX = (rRotatedSize.x != 0) ? (freeSpaceSize.x / rRotatedSize.x) : 1ULL;
								const uint64 countY = (rRotatedSize.y != 0) ? (freeSpaceSize.y / rRotatedSize.y) : 1ULL;
								uint64 countZ = 1ULL;
								if ((faceStackFlags & 1u) != 0 && rRotatedSize.z != 0)
								{
									countZ = freeSpaceSize.z / rRotatedSize.z;
								}

								const uint64 totalFit = countX * countY * countZ;
								if (totalFit > bestFitNumBoxes)
								{
									bestFitNumBoxes = totalFit;
									bestFitBlockSize = Vec3_tpl<uint64>(countX, countY, countZ);
									bestFitOrientation = orientation;
									bestFitRotatedBoxTypeSize = rRotatedSize;
									bestFitStackingSupportFlags = faceStackFlags;
								}

								return EOrientationActionForEach::Continue;
							});

						if (bestFitNumBoxes > 0)
						{
							CRY_ASSERT(!bestFitRotatedBoxTypeSize.IsAnyZero());
							CRY_ASSERT(!bestFitBlockSize.IsAnyZero());
							CRY_ASSERT(bestFitStackingSupportFlags > 0);
							CRY_ASSERT(bestFitStackingSupportFlags < (1 << (uint32(EPackingFace::NumFaces))));
							pTargetCargoGrid = pCandidateGrid;
							targetFreeSpaceIndex = fsIdx;
							break;
						}
					}

					if (targetFreeSpaceIndex != static_cast<size_t>(-1))
					{
						CRY_ASSERT(bestFitNumBoxes > 0);
						CRY_ASSERT(!bestFitRotatedBoxTypeSize.IsAnyZero());
						CRY_ASSERT(!bestFitBlockSize.IsAnyZero());
						CRY_ASSERT(bestFitStackingSupportFlags > 0);
						CRY_ASSERT(bestFitStackingSupportFlags < (1 << (uint32(EPackingFace::NumFaces))));
						break;
					}
				}

				if (targetFreeSpaceIndex == static_cast<size_t>(-1))
				{
					overallPackingResult = ECargoPackingResult::BoxesCantFit;
					break;
				}

				CRY_ASSERT(bestFitNumBoxes > 0);
				CRY_ASSERT(bestFitBlockSize != ZERO);
				CRY_ASSERT(bestFitBlockSize.GetVolume() >= bestFitNumBoxes);
				CRY_ASSERT(pTargetCargoGrid);
				CRY_ASSERT(!bestFitRotatedBoxTypeSize.IsAnyZero());
				CRY_ASSERT(!bestFitBlockSize.IsAnyZero());
				CRY_ASSERT(bestFitRotatedBoxTypeSize.GetVolume() == boxTypeSize.GetVolume());
				CRY_ASSERT(bestFitStackingSupportFlags > 0);
				CRY_ASSERT(bestFitStackingSupportFlags < (1 << (uint32(EPackingFace::NumFaces))));
				CRY_ASSERT(pTargetCargoGrid->capacityVolumeQCU.qcu >= pTargetCargoGrid->currentOccupancyVolumeQCU.qcu);
				CRY_ASSERT((pTargetCargoGrid->capacityVolumeQCU.qcu - pTargetCargoGrid->currentOccupancyVolumeQCU.qcu) >= boxTypeSize.GetVolume());
				CRY_ASSERT(startBoxTypeCursor <= endBoxTypeCursor);
				CRY_ASSERT(targetFreeSpaceIndex < pTargetCargoGrid->availableFreeSpaces.size());

				const ContainerPacking::SFreeSpace targetFreeSpace = pTargetCargoGrid->availableFreeSpaces[targetFreeSpaceIndex];
				const Vec3_tpl<uint64> freeSpaceOrigin = targetFreeSpace.gridBox.min;
				const Vec3_tpl<uint64> freeSpaceSize = targetFreeSpace.gridBox.GetSize();
				const uint64 freeSpaceVolumeQCU = freeSpaceSize.GetVolume();
				const SGridBox freeSpaceRelativeGridBox = SGridBox::FromMinAndSize(ZERO, freeSpaceSize);

				const uint64 numBoxesAdded = std::min(bestFitNumBoxes, numBoxesInBoxType);
				const size_t previousCargoEntriesSize = pTargetCargoGrid->items.size();
				const SCompressedYPRu8 packedOrientation = s_packingCompressedYPRu8s[static_cast<size_t>(bestFitOrientation)];
				const EPackingFace packedUpwardFace = s_upwardFacePerOrienation[static_cast<size_t>(bestFitOrientation)];
				const bool bBlockStackNone = (bestFitStackingSupportFlags & (1u << uint32(ECargoFaceStackingSupport::StackNone))) != 0;
				const bool bBlockStackSelf = (bestFitStackingSupportFlags & (1u << uint32(ECargoFaceStackingSupport::StackSelf))) != 0;
				const IEntityClass* pAboveSelfStackClass = bBlockStackSelf ? rCargoEntry.pEntityClass : nullptr;

				uint64 n = 0;
				Vec3_tpl<uint64> newBlockEntryDimensions(ZERO);
				for (uint64 zIdx = 0; zIdx < bestFitBlockSize.z && n < numBoxesAdded; ++zIdx)
				{
					for (uint64 yIdx = 0; yIdx < bestFitBlockSize.y && n < numBoxesAdded; ++yIdx)
					{
						for (uint64 xIdx = 0; xIdx < bestFitBlockSize.x && n < numBoxesAdded; ++xIdx)
						{
							const size_t boxIndex = startBoxTypeCursor;
							CRY_ASSERT(boxIndex < pendingEntries.size());
							ContainerPacking::SItem& rPendingCargoEntry = pendingEntries[boxIndex];
							CRY_ASSERT(rPendingCargoEntry.gridBox.min == ZERO);
							CRY_ASSERT(rPendingCargoEntry.creationRequest.quantity > 0);
							CRY_ASSERT(startBoxTypeCursor <= endBoxTypeCursor);

							const Vec3_tpl<uint64> relMin(
								xIdx * bestFitRotatedBoxTypeSize.x,
								yIdx * bestFitRotatedBoxTypeSize.y,
								zIdx * bestFitRotatedBoxTypeSize.z);
							const SGridBox itemGridBox = SGridBox::FromMinAndSize(freeSpaceOrigin + relMin, bestFitRotatedBoxTypeSize);

							ContainerPacking::SItem packedItem = rPendingCargoEntry;
							packedItem.creationRequest.quantity = 1;
							packedItem.creationRequest.targetRank.clear();
							packedItem.gridBox = itemGridBox;
							packedItem.orientation = packedOrientation;
							packedItem.upwardFace = packedUpwardFace;
							pTargetCargoGrid->items.emplace_back(std::move(packedItem));

							--rPendingCargoEntry.creationRequest.quantity;
							if (rPendingCargoEntry.creationRequest.quantity == 0)
							{
								++startBoxTypeCursor;
							}

							newBlockEntryDimensions.x = std::max(newBlockEntryDimensions.x, xIdx + 1);
							newBlockEntryDimensions.y = std::max(newBlockEntryDimensions.y, yIdx + 1);
							newBlockEntryDimensions.z = std::max(newBlockEntryDimensions.z, zIdx + 1);
							++n;
						}
					}
				}

				CRY_ASSERT((pTargetCargoGrid->items.size() - previousCargoEntriesSize) == numBoxesAdded);
				CRY_ASSERT(numBoxesAdded <= numBoxesInBoxType);
				numBoxesInBoxType -= numBoxesAdded;
				numCargoEntriesHandled += numBoxesAdded;
				CRY_ASSERT(numCargoEntriesHandled <= numCargoEntriesTotal);
				CRY_ASSERT(n == numBoxesAdded);
				CRY_ASSERT(numBoxesAdded > 0);
				CRY_ASSERT(bestFitBlockSize.GetVolume() > 0);
				CRY_ASSERT(newBlockEntryDimensions.GetVolume() <= bestFitBlockSize.GetVolume());

				const uint64 insertedVolumeQCU = numBoxesAdded * bestFitRotatedBoxTypeSize.GetVolume();
				pTargetCargoGrid->currentOccupancyVolumeQCU.qcu += insertedVolumeQCU;

				const Vec3_tpl<uint64> newBlockSizeQCU(
					newBlockEntryDimensions.x * bestFitRotatedBoxTypeSize.x,
					newBlockEntryDimensions.y * bestFitRotatedBoxTypeSize.y,
					newBlockEntryDimensions.z * bestFitRotatedBoxTypeSize.z);
				const SGridBox newBlockGridBox = SGridBox::FromMinAndSize(ZERO, newBlockSizeQCU);

				const uint64 numBoxesPerRow = bestFitBlockSize.x;
				const uint64 layerSize = bestFitBlockSize.x * bestFitBlockSize.y;
				const bool bBlockIsPerfectCuboid =
					(numBoxesAdded <= numBoxesPerRow) ||
					((numBoxesAdded % numBoxesPerRow) == 0 && (numBoxesAdded <= layerSize || (numBoxesAdded % layerSize) == 0));

				if (bBlockIsPerfectCuboid && newBlockGridBox == freeSpaceRelativeGridBox)
				{
					const std::vector<ContainerPacking::SFreeSpace>::iterator eraseIt = pTargetCargoGrid->availableFreeSpaces.begin() + targetFreeSpaceIndex;
					CargoGrid_OccupyFreeSpace(*pTargetCargoGrid, eraseIt, insertedVolumeQCU);
				}
				else if (bBlockIsPerfectCuboid &&
					newBlockGridBox.max.x == freeSpaceRelativeGridBox.max.x &&
					newBlockGridBox.max.y == freeSpaceRelativeGridBox.max.y)
				{
					const std::vector<ContainerPacking::SFreeSpace>::iterator updateIt = pTargetCargoGrid->availableFreeSpaces.begin() + targetFreeSpaceIndex;
					ContainerPacking::SFreeSpace updatedFreeSpace(
						SGridBox(
							Vec3_tpl<uint64>(targetFreeSpace.gridBox.min.x, targetFreeSpace.gridBox.min.y, targetFreeSpace.gridBox.min.z + newBlockGridBox.max.z + 1),
							targetFreeSpace.gridBox.max),
						pAboveSelfStackClass);
					CRY_ASSERT(updatedFreeSpace.gridBox.min.z < updatedFreeSpace.gridBox.max.z);
					if (bBlockStackNone)
					{
						CargoGrid_ShrinkAndEraseFreeSpace(*pTargetCargoGrid, updateIt, updatedFreeSpace.gridBox);
					}
					else
					{
						CargoGrid_ShrinkAndUpdateFreeSpace(*pTargetCargoGrid, updateIt, updatedFreeSpace);
						CoalesceFreeSpacesInRange(pTargetCargoGrid->availableFreeSpaces, 0, pTargetCargoGrid->availableFreeSpaces.size());
					}
				}
				else
				{
					CRY_ASSERT(pTargetCargoGrid->capacityVolumeQCU.qcu > pTargetCargoGrid->currentOccupancyVolumeQCU.qcu);
					const std::vector<ContainerPacking::SFreeSpace>::iterator eraseIt = pTargetCargoGrid->availableFreeSpaces.begin() + targetFreeSpaceIndex;
					CRY_ASSERT(eraseIt != pTargetCargoGrid->availableFreeSpaces.end());
					CargoGrid_OccupyFreeSpace(*pTargetCargoGrid, eraseIt, insertedVolumeQCU);
					CRY_ASSERT(!bBlockIsPerfectCuboid || (newBlockGridBox.max.x != freeSpaceRelativeGridBox.max.x || newBlockGridBox.max.y != freeSpaceRelativeGridBox.max.y));

					enum EPackSubSpace : uint8
					{
						SPACE_A = 0,
						SPACE_B = 1,
						SPACE_C = 2,
						SPACE_D = 3,
						SPACE_E = 4,
						SPACE_STAR2 = 5,
						SPACE_TOP_A = 6,
						SPACE_TOP_B = 7,
						SPACE_TOP_C = 8,
						SPACE_TOP_D = 9,
						SPACE_TOP_E = 10,
						NUM_PACK_SPACES = 11
					};

					ContainerPacking::SFreeSpace freeSpaces[NUM_PACK_SPACES];
					for (uint8 s = 0; s < NUM_PACK_SPACES; ++s)
					{
						freeSpaces[s] = ContainerPacking::SFreeSpace(SGridBox(), targetFreeSpace.pSelfStackClass);
					}

					CRY_ASSERT(newBlockGridBox.max.z <= freeSpaceRelativeGridBox.max.z);

					if (newBlockGridBox.max.x < freeSpaceRelativeGridBox.max.x)
					{
						freeSpaces[SPACE_A].gridBox = SGridBox(
							Vec3_tpl<uint64>(newBlockGridBox.max.x + 1, 0, 0),
							Vec3_tpl<uint64>(freeSpaceRelativeGridBox.max.x, newBlockGridBox.max.y, freeSpaceRelativeGridBox.max.z));
					}

					if (newBlockGridBox.max.y < freeSpaceRelativeGridBox.max.y)
					{
						freeSpaces[SPACE_B].gridBox = SGridBox(
							Vec3_tpl<uint64>(0, newBlockGridBox.max.y + 1, 0),
							Vec3_tpl<uint64>(newBlockGridBox.max.x, freeSpaceRelativeGridBox.max.y, freeSpaceRelativeGridBox.max.z));
					}

					if (newBlockGridBox.max.x < freeSpaceRelativeGridBox.max.x && newBlockGridBox.max.y < freeSpaceRelativeGridBox.max.y)
					{
						const SGridBox gridBoxStar(
							Vec3_tpl<uint64>(newBlockGridBox.max.x + 1, newBlockGridBox.max.y + 1, 0),
							freeSpaceRelativeGridBox.max);
						if (freeSpaces[SPACE_B].gridBox.GetVolume() > freeSpaces[SPACE_A].gridBox.GetVolume())
						{
							CRY_ASSERT(freeSpaces[SPACE_B].gridBox.max.x + 1 == gridBoxStar.min.x);
							CRY_ASSERT(freeSpaces[SPACE_B].gridBox.min.y == gridBoxStar.min.y);
							CRY_ASSERT(freeSpaces[SPACE_B].gridBox.max.y == gridBoxStar.max.y);
							freeSpaces[SPACE_B].gridBox.Add(gridBoxStar);
						}
						else
						{
							CRY_ASSERT(freeSpaces[SPACE_A].gridBox.max.y + 1 == gridBoxStar.min.y);
							CRY_ASSERT(freeSpaces[SPACE_A].gridBox.min.x == gridBoxStar.min.x);
							CRY_ASSERT(freeSpaces[SPACE_A].gridBox.max.x == gridBoxStar.max.x);
							freeSpaces[SPACE_A].gridBox.Add(gridBoxStar);
						}
					}

					uint64 nonStackableWastedVolume = 0;
					if (bBlockIsPerfectCuboid)
					{
						if (newBlockGridBox.max.z < freeSpaceRelativeGridBox.max.z)
						{
							const SGridBox aboveBox(
								Vec3_tpl<uint64>(0, 0, newBlockGridBox.max.z + 1),
								Vec3_tpl<uint64>(newBlockGridBox.max.x, newBlockGridBox.max.y, freeSpaceRelativeGridBox.max.z));
							if (bBlockStackNone)
							{
								nonStackableWastedVolume += aboveBox.GetVolume();
							}
							else
							{
								freeSpaces[SPACE_C].gridBox = aboveBox;
								freeSpaces[SPACE_C].pSelfStackClass = pAboveSelfStackClass;
							}
						}
					}
					else if (numBoxesAdded < layerSize)
					{
						CRY_ASSERT(numBoxesPerRow < numBoxesAdded);
						CRY_ASSERT(bestFitBlockSize.y > 1);

						const uint64 fullRowLength = numBoxesPerRow * bestFitRotatedBoxTypeSize.x;
						CRY_ASSERT(fullRowLength > 0);
						const uint64 numFullRows = numBoxesAdded / numBoxesPerRow;
						const uint64 onlyFullRowsDepth = numFullRows * bestFitRotatedBoxTypeSize.y;
						CRY_ASSERT(onlyFullRowsDepth > 0);
						const uint64 partialRowLength = (numBoxesAdded % numBoxesPerRow) * bestFitRotatedBoxTypeSize.x;
						CRY_ASSERT(partialRowLength > 0);

						if (!bBlockStackNone && newBlockGridBox.max.z < freeSpaceRelativeGridBox.max.z)
						{
							freeSpaces[SPACE_D].gridBox = SGridBox(
								Vec3_tpl<uint64>(0, 0, newBlockGridBox.max.z + 1),
								Vec3_tpl<uint64>(fullRowLength - 1, onlyFullRowsDepth - 1, freeSpaceRelativeGridBox.max.z));
							freeSpaces[SPACE_D].pSelfStackClass = pAboveSelfStackClass;
							CRY_ASSERT(freeSpaces[SPACE_D].gridBox.IsValid());

							freeSpaces[SPACE_E].gridBox = SGridBox(
								Vec3_tpl<uint64>(0, onlyFullRowsDepth, newBlockGridBox.max.z + 1),
								Vec3_tpl<uint64>(partialRowLength - 1, newBlockGridBox.max.y, freeSpaceRelativeGridBox.max.z));
							freeSpaces[SPACE_E].pSelfStackClass = pAboveSelfStackClass;
							CRY_ASSERT(freeSpaces[SPACE_E].gridBox.IsValid());
						}
						else if (bBlockStackNone && newBlockGridBox.max.z < freeSpaceRelativeGridBox.max.z)
						{
							const uint64 aboveHeight = freeSpaceRelativeGridBox.max.z - newBlockGridBox.max.z;
							nonStackableWastedVolume += (fullRowLength * onlyFullRowsDepth + partialRowLength * bestFitRotatedBoxTypeSize.y) * aboveHeight;
						}

						freeSpaces[SPACE_STAR2].gridBox = SGridBox(
							Vec3_tpl<uint64>(partialRowLength, onlyFullRowsDepth, 0),
							Vec3_tpl<uint64>(fullRowLength - 1, newBlockGridBox.max.y, freeSpaceRelativeGridBox.max.z));
						CRY_ASSERT(freeSpaces[SPACE_STAR2].gridBox.IsValid());
					}
					else
					{
						CRY_ASSERT(bestFitRotatedBoxTypeSize.z > 0);
						CRY_ASSERT(newBlockGridBox.max.z > bestFitRotatedBoxTypeSize.z);
						CRY_ASSERT(bestFitBlockSize.z > 1);
						CRY_ASSERT(layerSize < numBoxesAdded);

						const uint64 baseMaxZ = newBlockGridBox.max.z - bestFitRotatedBoxTypeSize.z;
						const uint64 boxesTopLayer = numBoxesAdded % layerSize;
						const uint64 initialRowBoxes = std::min(boxesTopLayer, numBoxesPerRow);
						const uint64 initialRowRowLength = initialRowBoxes * bestFitRotatedBoxTypeSize.x;
						CRY_ASSERT(initialRowRowLength > 0);
						CRY_ASSERT(bestFitBlockSize.x > 0);
						const uint64 numRowsTopLayer = (boxesTopLayer + numBoxesPerRow - 1) / numBoxesPerRow;
						CRY_ASSERT(numRowsTopLayer > 0);
						const uint64 allRowsTopLayerDepth = numRowsTopLayer * bestFitRotatedBoxTypeSize.y;
						CRY_ASSERT(allRowsTopLayerDepth > 0);

						if (initialRowRowLength - 1 < newBlockGridBox.max.x)
						{
							freeSpaces[SPACE_D].gridBox = SGridBox(
								Vec3_tpl<uint64>(initialRowRowLength, 0, baseMaxZ + 1),
								Vec3_tpl<uint64>(newBlockGridBox.max.x, allRowsTopLayerDepth - 1, freeSpaceRelativeGridBox.max.z));
							freeSpaces[SPACE_D].pSelfStackClass = pAboveSelfStackClass;
						}

						if (allRowsTopLayerDepth - 1 < newBlockGridBox.max.y)
						{
							freeSpaces[SPACE_E].gridBox = SGridBox(
								Vec3_tpl<uint64>(0, allRowsTopLayerDepth, baseMaxZ + 1),
								Vec3_tpl<uint64>(initialRowRowLength - 1, newBlockGridBox.max.y, freeSpaceRelativeGridBox.max.z));
							freeSpaces[SPACE_E].pSelfStackClass = pAboveSelfStackClass;
						}

						if (initialRowRowLength - 1 < newBlockGridBox.max.x && allRowsTopLayerDepth - 1 < newBlockGridBox.max.y)
						{
							const SGridBox gridBoxStarStar(
								Vec3_tpl<uint64>(initialRowRowLength, allRowsTopLayerDepth, baseMaxZ + 1),
								Vec3_tpl<uint64>(newBlockGridBox.max.x, newBlockGridBox.max.y, freeSpaceRelativeGridBox.max.z));
							if (freeSpaces[SPACE_E].gridBox.GetVolume() > freeSpaces[SPACE_D].gridBox.GetVolume())
							{
								CRY_ASSERT(freeSpaces[SPACE_E].gridBox.max.x + 1 == gridBoxStarStar.min.x);
								CRY_ASSERT(freeSpaces[SPACE_E].gridBox.min.y == gridBoxStarStar.min.y);
								CRY_ASSERT(freeSpaces[SPACE_E].gridBox.max.y == gridBoxStarStar.max.y);
								freeSpaces[SPACE_E].gridBox.Add(gridBoxStarStar);
							}
							else
							{
								CRY_ASSERT(freeSpaces[SPACE_D].gridBox.max.y + 1 == gridBoxStarStar.min.y);
								CRY_ASSERT(freeSpaces[SPACE_D].gridBox.min.x == gridBoxStarStar.min.x);
								CRY_ASSERT(freeSpaces[SPACE_D].gridBox.max.x == gridBoxStarStar.max.x);
								freeSpaces[SPACE_D].gridBox.Add(gridBoxStarStar);
							}
						}

						const uint64 partialRowLength = (boxesTopLayer % numBoxesPerRow) * bestFitRotatedBoxTypeSize.x;
						if (partialRowLength > 0 && numRowsTopLayer > 1)
						{
							CRY_ASSERT(partialRowLength > 0);
							CRY_ASSERT(numRowsTopLayer > 1);
							const uint64 onlyFullRowsDepth = (numRowsTopLayer - 1) * bestFitRotatedBoxTypeSize.y;
							CRY_ASSERT(onlyFullRowsDepth > 0);

							freeSpaces[SPACE_TOP_A].gridBox = SGridBox(
								Vec3_tpl<uint64>(partialRowLength, onlyFullRowsDepth, baseMaxZ + 1),
								Vec3_tpl<uint64>(initialRowRowLength - 1, allRowsTopLayerDepth - 1, freeSpaceRelativeGridBox.max.z));
							freeSpaces[SPACE_TOP_A].pSelfStackClass = pAboveSelfStackClass;

							if (!bBlockStackNone && newBlockGridBox.max.z < freeSpaceRelativeGridBox.max.z)
							{
								freeSpaces[SPACE_TOP_B].gridBox = SGridBox(
									Vec3_tpl<uint64>(0, 0, newBlockGridBox.max.z + 1),
									Vec3_tpl<uint64>(initialRowRowLength - 1, onlyFullRowsDepth - 1, freeSpaceRelativeGridBox.max.z));
								freeSpaces[SPACE_TOP_B].pSelfStackClass = pAboveSelfStackClass;

								freeSpaces[SPACE_TOP_C].gridBox = SGridBox(
									Vec3_tpl<uint64>(0, onlyFullRowsDepth, newBlockGridBox.max.z + 1),
									Vec3_tpl<uint64>(partialRowLength - 1, allRowsTopLayerDepth - 1, freeSpaceRelativeGridBox.max.z));
								freeSpaces[SPACE_TOP_C].pSelfStackClass = pAboveSelfStackClass;
							}
							else if (bBlockStackNone && newBlockGridBox.max.z < freeSpaceRelativeGridBox.max.z)
							{
								const uint64 aboveHeight = freeSpaceRelativeGridBox.max.z - newBlockGridBox.max.z;
								nonStackableWastedVolume += (initialRowRowLength * onlyFullRowsDepth + partialRowLength * bestFitRotatedBoxTypeSize.y) * aboveHeight;
							}
						}
						else if (!bBlockStackNone && newBlockGridBox.max.z < freeSpaceRelativeGridBox.max.z)
						{
							freeSpaces[SPACE_TOP_B].gridBox = SGridBox(
								Vec3_tpl<uint64>(0, 0, newBlockGridBox.max.z + 1),
								Vec3_tpl<uint64>(initialRowRowLength - 1, allRowsTopLayerDepth - 1, freeSpaceRelativeGridBox.max.z));
							freeSpaces[SPACE_TOP_B].pSelfStackClass = pAboveSelfStackClass;
						}
						else if (bBlockStackNone && newBlockGridBox.max.z < freeSpaceRelativeGridBox.max.z)
						{
							const uint64 aboveHeight = freeSpaceRelativeGridBox.max.z - newBlockGridBox.max.z;
							nonStackableWastedVolume += initialRowRowLength * allRowsTopLayerDepth * aboveHeight;
						}
					}

					uint64 totalSubSpaceVolume = nonStackableWastedVolume;
					for (uint8 s = 0; s < NUM_PACK_SPACES; ++s)
					{
						if (freeSpaces[s].gridBox.IsValid())
						{
							totalSubSpaceVolume += freeSpaces[s].gridBox.GetVolume();
						}
					}
					CRY_ASSERT(totalSubSpaceVolume == freeSpaceVolumeQCU - insertedVolumeQCU);

					const size_t coalesceStart = pTargetCargoGrid->availableFreeSpaces.size();
					for (uint8 s = 0; s < NUM_PACK_SPACES; ++s)
					{
						const ContainerPacking::SFreeSpace& rFreeSpace = freeSpaces[s];
						CRY_ASSERT(rFreeSpace.pSelfStackClass != kInvalidSelfStackClass);
						if (!rFreeSpace.gridBox.IsValid())
						{
							continue;
						}
						SGridBox movedBox = rFreeSpace.gridBox;
						movedBox.Move(freeSpaceOrigin);
						CargoGrid_AddFreeSpace(*pTargetCargoGrid, ContainerPacking::SFreeSpace(movedBox, rFreeSpace.pSelfStackClass));
					}

					if (coalesceStart < pTargetCargoGrid->availableFreeSpaces.size())
					{
						CoalesceFreeSpacesInRange(pTargetCargoGrid->availableFreeSpaces, coalesceStart, pTargetCargoGrid->availableFreeSpaces.size());
					}
				}

				CRY_ASSERT(((numBoxesInBoxType == 0) && (startBoxTypeCursor == (endBoxTypeCursor + 1))) || startBoxTypeCursor <= endBoxTypeCursor);
			}

			i = endBoxTypeCursor + 1;
		}

		CRY_ASSERT(numEntriesByGridBeforePackingPass.size() == rPackingPlan.containers.size());
		for (size_t gridIdx = 0; gridIdx < rPackingPlan.containers.size(); ++gridIdx)
		{
			ContainerPacking::SContainer& rCargoGridData = rPackingPlan.containers[gridIdx];
			const size_t numEntriesBeforePackingPass = numEntriesByGridBeforePackingPass[gridIdx];
			CRY_ASSERT(numEntriesBeforePackingPass <= rCargoGridData.items.size());

			for (size_t entryIdx = numEntriesBeforePackingPass; entryIdx < rCargoGridData.items.size(); ++entryIdx)
			{
				ContainerPacking::SItem& rCargoEntry = rCargoGridData.items[entryIdx];
				CRY_ASSERT(rCargoEntry.creationRequest.entityClassGUID != CryGUID::Construct(0,0));
				CRY_ASSERT(rCargoEntry.creationRequest.quantity == 1);
				CRY_ASSERT(rCargoEntry.creationRequest.targetRank.empty());
				rCargoEntry.creationRequest.targetRank = InventoryUtils::ConvertGridPosAndCYPRToRank(
					rCargoGridData.size,
					rCargoGridData.cellSize,
					rCargoEntry.gridBox.min,
					rCargoEntry.orientation);
				CRY_ASSERT(!rCargoEntry.creationRequest.targetRank.empty());
			}
		}

		CRY_ASSERT((overallPackingResult != ECargoPackingResult::Success) || (numCargoEntriesHandled == numCargoEntriesTotal));
		if (overallPackingResult != ECargoPackingResult::Success)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"[$$] Failed to generate packing plan! Failed for the reason [$$]",
				"CargoPacking::GenerateCargoPackingPlan",
				SerializedMetaDataEnumLookupFromValue(overallPackingResult));
		}

		CRY_ASSERT(ValidateCargoGrids(rPackingPlan.containers, DEFAULT_VALIDATION));
		return overallPackingResult;
	}

	ECargoPackingResult GenerateCargoUnpackingPlan(ContainerPacking::SUnpackingPlan& rUnpackingPlan)
	{
		CIG_PROFILE_FUNCTION(PROFILE_GAME_CARGO);

		CRY_ASSERT(rUnpackingPlan.repackingPlan.initState == SPackingPlan::EInitializationState::Initialized);

		GridSquareTree<const ContainerPacking::SItem, uint16> occludedAreas;
		std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> repackPendingEntries;
		repackPendingEntries.reserve(16);

		for (ContainerPacking::SContainer& rContainer : rUnpackingPlan.repackingPlan.containers)
		{
			occludedAreas.Clear();

			size_t firstUnpackedIndex = 0;
			while (firstUnpackedIndex < rContainer.items.size())
			{
				if (rContainer.items[firstUnpackedIndex].creationRequest.quantity < 0)
				{
					break;
				}
				++firstUnpackedIndex;
			}

			rUnpackingPlan.unpackedEntriesByContainer.emplace_back(ContainerPacking::SUnpackingPlan::SUnpackedContainer{ rContainer, {} });
			std::vector<ContainerPacking::SItem>& unpackedEntries = rUnpackingPlan.unpackedEntriesByContainer.back().unpackedEntries;

			const std::vector<ContainerPacking::SItem>::iterator eraseIt = std::remove_if(
				rContainer.items.begin() + firstUnpackedIndex,
				rContainer.items.end(),
				[&unpackedEntries](ContainerPacking::SItem& rEntry) -> bool
				{
					if (rEntry.creationRequest.quantity < 0)
					{
						unpackedEntries.emplace_back(std::move(rEntry));
						return true;
					}
					return false;
				});

			if (unpackedEntries.empty())
			{
				CRY_ASSERT(eraseIt == rContainer.items.end());
				rUnpackingPlan.unpackedEntriesByContainer.pop_back();
				continue;
			}

			rContainer.items.erase(eraseIt, rContainer.items.end());

			for (const ContainerPacking::SItem& rUnpackedItem : unpackedEntries)
			{
				const SGridSquare square(rUnpackedItem.gridBox.min.x, rUnpackedItem.gridBox.min.y, rUnpackedItem.gridBox.max.x, rUnpackedItem.gridBox.max.y);
				occludedAreas.Insert(square, &rUnpackedItem);
			}

			const std::vector<ContainerPacking::SItem>::iterator repackEraseIt = std::remove_if(
				rContainer.items.begin() + firstUnpackedIndex,
				rContainer.items.end(),
				[&repackPendingEntries, &occludedAreas, &unpackedEntries](ContainerPacking::SItem& rEntry) -> bool
				{
					bool bOverlap = false;
					const SGridSquare entryArea(rEntry.gridBox.min.x, rEntry.gridBox.min.y, rEntry.gridBox.max.x, rEntry.gridBox.max.y);
					occludedAreas.ExecuteOnEntriesInSquare(
						entryArea,
						[&bOverlap](const ContainerPacking::SItem&)
						{
							bOverlap = true;
						});

					if (!bOverlap)
					{
						return false;
					}

					const AngYPR_tpl<uint8> inverseYPR = rEntry.orientation.UnpackInverse();
					const Vec3_tpl<uint64> unrotatedSize = ContainerPacking::TransformDimensionsByOrientation(rEntry.gridBox.GetSize(), inverseYPR);
					rEntry.gridBox = SGridBox::FromSize(unrotatedSize);
					rEntry.creationRequest.targetRank = kInvalidInventoryContainerItemRank;
					rEntry.orientation = SCompressedYPRu8(0);
					rEntry.upwardFace = ContainerPacking::EPackingFace::Top;

					unpackedEntries.push_back(rEntry);
					repackPendingEntries.emplace_back(std::move(rEntry));
					occludedAreas.Insert(entryArea, &repackPendingEntries.back());
					return true;
				});

			rContainer.items.erase(repackEraseIt, rContainer.items.end());
			rContainer.numEntriesBeforePacking = rContainer.items.size();
			std::reverse(unpackedEntries.begin(), unpackedEntries.end());
		}

		for (ContainerPacking::SUnpackingPlan::SUnpackedContainer& rUnpackedGrid : rUnpackingPlan.unpackedEntriesByContainer)
		{
			for (const ContainerPacking::SItem& rUnpackedItem : rUnpackedGrid.unpackedEntries)
			{
				const uint64 entryVolume = rUnpackedItem.gridBox.GetVolume();
				CRY_ASSERT(rUnpackedGrid.rContainer.currentOccupancyVolumeQCU.qcu >= entryVolume);
				rUnpackedGrid.rContainer.currentOccupancyVolumeQCU.qcu -= entryVolume;
			}
		}

		if (repackPendingEntries.empty())
		{
			return ECargoPackingResult::Success;
		}

		for (ContainerPacking::SContainer& rContainer : rUnpackingPlan.repackingPlan.containers)
		{
			for (const ContainerPacking::SItem& rRepackedEntry : repackPendingEntries)
			{
				for (const ContainerPacking::SItem& rExistingEntry : rContainer.items)
				{
					CRY_ASSERT(rExistingEntry.entityId != rRepackedEntry.entityId);
				}
			}

			CRY_ASSERT(rContainer.numEntriesBeforePacking == rContainer.items.size());
			const ECargoPackingResult freeSpaceResult = GenerateFreeSpaces(rContainer);
			if (freeSpaceResult != ECargoPackingResult::Success)
			{
				CIG_TRACE_ERROR(
					{ ETraceTag::Cargo },
					"Failed to generate free spaces for cargo grid for the reason [$$]!",
					SerializedMetaDataEnumLookupFromValue(freeSpaceResult));
				return freeSpaceResult;
			}
		}

		ECargoPackingResult repackResult = ECargoPackingResult::BoxesCantFit;
		uint8 retryCount = 0;
		do
		{
			if (repackResult != ECargoPackingResult::BoxesCantFit)
			{
				break;
			}

			repackResult = GenerateCargoPackingPlan(repackPendingEntries, rUnpackingPlan.repackingPlan);
			if (repackResult != ECargoPackingResult::Success)
			{
				if (repackResult != ECargoPackingResult::BoxesCantFit)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Cargo },
						"repacking failed for the reason [$$]!",
						SerializedMetaDataEnumLookupFromValue(repackResult));
					return repackResult;
				}

				++retryCount;
				const std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>>::iterator rmIt = std::remove_if(
					repackPendingEntries.begin(),
					repackPendingEntries.end(),
					[](const ContainerPacking::SItem& rPendingItem) -> bool
					{
						CRY_ASSERT(rPendingItem.creationRequest.quantity >= 0);
						return rPendingItem.creationRequest.quantity == 0;
					});
				repackPendingEntries.erase(rmIt, repackPendingEntries.end());
			}
		}
		while (retryCount < 4);

		if (repackResult != ECargoPackingResult::Success)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Failed to repack cargo grid for the reason [$$]!",
				SerializedMetaDataEnumLookupFromValue(repackResult));
		}

		return repackResult;
	}

	void SortUnpackingPlanContainersItems(ContainerPacking::SUnpackingPlan& rUnpackingPlan)
	{
		for (ContainerPacking::SContainer& rContainer : rUnpackingPlan.repackingPlan.containers)
		{
			eastl::quick_sort(
				rContainer.items.begin(),
				rContainer.items.end(),
				[](const ContainerPacking::SItem& rEntryA, const ContainerPacking::SItem& rEntryB) -> bool
				{
					if (rEntryA.gridBox.min.z != rEntryB.gridBox.min.z)
					{
						return rEntryA.gridBox.min.z < rEntryB.gridBox.min.z;
					}
					if (rEntryA.gridBox.min.y != rEntryB.gridBox.min.y)
					{
						return rEntryA.gridBox.min.y < rEntryB.gridBox.min.y;
					}
					CRY_ASSERT(rEntryA.gridBox.min.x != rEntryB.gridBox.min.x);
					return rEntryA.gridBox.min.x < rEntryB.gridBox.min.x;
				});
		}
	}

	void Unpack_CollectDeletionRequests(
		const ContainerPacking::SUnpackingPlan& rUnpackingPlan,
		EUnpackMarkedFlags collectedFlags,
		TDeletionRequests& rDeletionRequests)
	{
		rDeletionRequests.clear();
		rDeletionRequests.reserve(rUnpackingPlan.unpackedEntriesByContainer.size());

		for (const ContainerPacking::SUnpackingPlan::SUnpackedContainer& rUnpackedGrid : rUnpackingPlan.unpackedEntriesByContainer)
		{
			if (rUnpackedGrid.unpackedEntries.empty())
			{
				continue;
			}

			const SInventoryId containerInvId = SInventoryId::Container(rUnpackedGrid.rContainer.containerId);
			const std::pair<TDeletionRequests::iterator, bool> insertIt = rDeletionRequests.insert(
				std::make_pair(containerInvId, std::vector<SDeleteItemRequestParams>()));
			CRY_ASSERT(insertIt.second);

			for (const ContainerPacking::SItem& rUnpackedEntry : rUnpackedGrid.unpackedEntries)
			{
				CRY_ASSERT(rUnpackedEntry.creationRequest.quantity < 0 || rUnpackedEntry.creationRequest.quantity == 1);

				bool bShouldCollect = false;
				if (rUnpackedEntry.creationRequest.quantity == ContainerPacking::SUnpackingPlan::kMarkedUnpacked)
				{
					CRY_ASSERT(rUnpackedEntry.creationRequest.updateContext.m_associatedEntityId != INVALID_ENTITYID);
					bShouldCollect = (collectedFlags & eUMF_Unpacked) != 0;
				}
				else if (rUnpackedEntry.creationRequest.quantity == ContainerPacking::SUnpackingPlan::kMarkedSplit)
				{
					CRY_ASSERT(rUnpackedEntry.resourceValueMap.size() > 0);
					bShouldCollect = (collectedFlags & eUMF_Split) != 0;
				}
				else if (rUnpackedEntry.creationRequest.quantity == ContainerPacking::SUnpackingPlan::kMarkedRepacked)
				{
					bShouldCollect = (collectedFlags & eUMF_Repacked) != 0;
				}

				if (bShouldCollect)
				{
					int32 deleteAmount = 1;
					insertIt.first->second.emplace_back(
						rUnpackedEntry.entityId,
						rUnpackedEntry.creationRequest.entityClassGUID,
						deleteAmount,
						rUnpackedEntry.creationRequest.ownerId);
				}
			}
		}
	}

	void Unpack_CollectRepackMoveRequests(const ContainerPacking::SUnpackingPlan& rUnpackingPlan, TRepackRequests& rRepackRequests)
	{
		rRepackRequests.clear();

		for (const ContainerPacking::SContainer& rRepackedGrid : rUnpackingPlan.repackingPlan.containers)
		{
			CRY_ASSERT(rRepackedGrid.containerId != INVALID_ENTITYID);
			CRY_ASSERT(rRepackedGrid.items.size() >= rRepackedGrid.numEntriesBeforePacking);

			for (size_t idx = rRepackedGrid.numEntriesBeforePacking; idx < rRepackedGrid.items.size(); ++idx)
			{
				const ContainerPacking::SItem& rUnpackedEntry = rRepackedGrid.items[idx];
				CRY_ASSERT(
					rUnpackedEntry.creationRequest.quantity == SUnpackingPlan::kMarkedRepacked ||
					rUnpackedEntry.creationRequest.updateContext.m_associatedEntityId != INVALID_ENTITYID);

				const TRepackContext context(rUnpackedEntry.creationRequest.updateContext.m_associatedEntityId, rRepackedGrid.containerId);
				SRepackUpdates& rUpdates = rRepackRequests[context];

				SMoveItemRequest& rMoveRequest = rUpdates.moveItemRequests.emplace_back();
				rMoveRequest.itemGEID = rUnpackedEntry.entityId;
				rMoveRequest.itemClassGUID = rUnpackedEntry.creationRequest.entityClassGUID;
				rMoveRequest.legalOwnerGEID = rUnpackedEntry.creationRequest.ownerId;
				rMoveRequest.rank = rUnpackedEntry.creationRequest.targetRank;

				rUpdates.itemRanks.emplace_back(rUnpackedEntry.creationRequest.targetRank);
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
		ContainerPacking::SPackingPlan& rPackingPlan)
	{
		if (capacity < occupancyEffective)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Cargo grid of class [$$] has an effective occupancy that exceeds the grid capacity! Failed for parent with the entity id [$$] of the entity class [$$]",
				pGridClass->GetName(),
				parentEntityId,
				parentClassName);
			return ECargoPackingResult::CargoGridOccupancyExceedsCapacity;
		}

		const DataCoreRecordRef<SInventoryContainerDef>& rContainerParams = pInventoryContainerParams->m_containerParams;
		if (rContainerParams == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Cargo grid class [$$] does not have a valid container record defined in the Inventory Container Component params! Failed for parent with the entity id [$$] of the entity class [$$]",
				pGridClass->GetName(),
				parentEntityId,
				parentClassName);
			return ECargoPackingResult::CargoGridClassInvalid;
		}

		const EInventoryContainerType containerType = rContainerParams->inventoryType->GetContainerType();
		if (containerType != EInventoryContainerType::Open && containerType != EInventoryContainerType::OpenGrid)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Cargo grid class [$$] is not an open inventory container! Failed for parent with the entity id [$$] of the entity class [$$]",
				pGridClass->GetName(),
				parentEntityId,
				parentClassName);
			return ECargoPackingResult::CargoGridClassInvalid;
		}

		const SInventoryOpenContainerTypeDef* pOpenInventoryParams = rContainerParams->GetOpenInventoryParams();
		if (pOpenInventoryParams == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Cargo grid class [$$] does not have Open Inventory Container params! Failed for parent with the entity id [$$] of the entity class [$$]",
				pGridClass->GetName(),
				parentEntityId,
				parentClassName);
			return ECargoPackingResult::CargoGridClassInvalid;
		}

		const Vec3_tpl<uint64> cargoGridDimensions = ContainerPacking::Vec3ToVec3qcu(rContainerParams->interiorDimensions);
		if (cargoGridDimensions.x > kMaxContainerGridDimensionQCU ||
			cargoGridDimensions.y > kMaxContainerGridDimensionQCU ||
			cargoGridDimensions.z > kMaxContainerGridDimensionQCU)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Cargo grid class [$$] has a dimension larger than [$$] meters, which is currently unsupported! Failed for parent with the entity id [$$] of the entity class [$$]",
				pGridClass->GetName(),
				kMaxContainerGridDimensionMeters,
				parentEntityId,
				parentClassName);
			return ECargoPackingResult::CargoGridDimensionTooLarge;
		}

		const Vec3_tpl<uint64>& rOneSCUDims = ContainerPacking::s_boxQCUSizes[static_cast<size_t>(ContainerPacking::EBoxSCUSize::OneSCU)];
		const bool bDimensionsSCUAligned =
			(cargoGridDimensions.x % rOneSCUDims.x == 0) &&
			(cargoGridDimensions.y % rOneSCUDims.y == 0) &&
			(cargoGridDimensions.z % rOneSCUDims.z == 0);
		if (!bDimensionsSCUAligned)
		{
			CIG_DATA_ASSERT(
				pGridClass->GetName(),
				EDevTeam::Ship,
				bDimensionsSCUAligned,
				"Cargo grid class[%s] dimensions are not One SCU aligned! Failed for parent with the entity id [%llu] of the entity class [%s]",
				pGridClass->GetName(),
				static_cast<uint64>(parentEntityId),
				parentClassName);
			return ECargoPackingResult::CargoGridDimensionNonSCUAligned;
		}

		if (rContainerParams->capacity.GetMicroCargoUnits() > kMaxContainerGridVolumeSCU.microCargoUnits)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Cargo grid class [$$] has a volume larger than [$$] SCU, which is currently unsupported! Failed for parent with the entity id [$$] of the entity class [$$]",
				pGridClass->GetName(),
				kMaxContainerGridVolumeSCU.GetFractionalStandardCargoUnits(),
				parentEntityId,
				parentClassName);
			return ECargoPackingResult::CargoGridVolumeTooLarge;
		}

		const Vec3_tpl<uint64> maxItemDimension = ContainerPacking::Vec3ToVec3qcu(pOpenInventoryParams->maxPermittedItemSize);
		const bool bHasNonZeroMaxItem = (maxItemDimension.x != 0 || maxItemDimension.y != 0 || maxItemDimension.z != 0);
		const bool bIsSizeValid = !bHasNonZeroMaxItem || (maxItemDimension.x != 0 && maxItemDimension.y != 0 && maxItemDimension.z != 0);

		const Vec3_tpl<uint64> largestBoxFitForGrid = (g_pCargoSystemCVars->g_cargo.enforceMaxPermittedSizeForCargoGrid == 1 && bIsSizeValid && bHasNonZeroMaxItem)
			? ContainerPacking::Vec3ToVec3qcu(pOpenInventoryParams->maxPermittedItemSize)
			: ContainerPacking::Vec3ToVec3qcu(rContainerParams->interiorDimensions);

		if (!bIsSizeValid)
		{
			CIG_DATA_ASSERT(
				rContainerParams.GetGUIDString().c_str(),
				EDevTeam::Design,
				bIsSizeValid,
				"maxPermittedItemSize data setting contain a zero and will not be enforced, please update the data. [%s]",
				rContainerParams.GetName().c_str());
		}

		CRY_ASSERT(!largestBoxFitForGrid.IsAnyZero());

		std::vector<SGridBox> occlusionsCopy = rOcclusions;
		for (SGridBox& rOcclusion : occlusionsCopy)
		{
			rOcclusion.min.z = 0;
			rOcclusion.max.z = cargoGridDimensions.z - 1;
		}

		const SGridCellSize cellSize = pOpenInventoryParams->gridCellSize->GetCellSize();
		const SQuantizedContainerUnit capacityQcu = ContainerPacking::CargoVolumeToQCUVolume(capacity);
		const SQuantizedContainerUnit occupancyQcu = ContainerPacking::CargoVolumeToQCUVolume(occupancyEffective);

		std::vector<ContainerPacking::SFreeSpace> emptyFreeSpaces;
		std::vector<ContainerPacking::SItem> emptyItems;
		ContainerPacking::SContainer& rContainer = rPackingPlan.containers.emplace_back(
			std::move(emptyFreeSpaces),
			0ULL,
			std::move(emptyItems),
			std::move(occlusionsCopy),
			cargoGridDimensions,
			occupancyQcu,
			capacityQcu,
			pGridClass,
			containerId,
			0ULL,
			cellSize,
			largestBoxFitForGrid);

		CRY_ASSERT(rContainer.capacityVolumeQCU.qcu >= rContainer.currentOccupancyVolumeQCU.qcu);
		CRY_ASSERT(rContainer.capacityVolumeQCU.qcu == cargoGridDimensions.GetVolume());
		CRY_ASSERT(capacity.GetMicroCargoUnits() >= occupancyEffective.GetMicroCargoUnits());

		const size_t estimatedItems = static_cast<size_t>((capacity.GetMicroCargoUnits() - occupancyEffective.GetMicroCargoUnits()) / static_cast<int64>(largestBoxFitForGrid.GetVolume())) + numExistingEntries;
		rContainer.items.reserve(estimatedItems);

		return ECargoPackingResult::Success;
	}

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
		std::vector<std::pair<CryGUID, ContainerPacking::SItem>, TempAllocator<std::pair<CryGUID, ContainerPacking::SItem>>>& rCachedEntries)
	{
		std::vector<std::pair<CryGUID, ContainerPacking::SItem>, TempAllocator<std::pair<CryGUID, ContainerPacking::SItem>>>::iterator cachedIt = rCachedEntries.end();
		for (std::vector<std::pair<CryGUID, ContainerPacking::SItem>, TempAllocator<std::pair<CryGUID, ContainerPacking::SItem>>>::reverse_iterator rit = rCachedEntries.rbegin();
			rit != rCachedEntries.rend();
			++rit)
		{
			if (rit->first == rEntryClassGUID)
			{
				cachedIt = (rit + 1).base();
				break;
			}
		}

		Vec3_tpl<uint64> posQcu(ZERO);
		SCompressedYPRu8 orientation(0);
		InventoryUtils::ConvertRankToGridPosAndCYPR(rContainer.size, rContainer.cellSize, rEntryRank, posQcu, orientation);

		const AngYPR_tpl<uint8> unpackedYPR = orientation.Unpack();
		const ContainerPacking::EPackingFace mostUpwardFace = ContainerPacking::FindMostUpwardFace(unpackedYPR);

		if (posQcu.x >= rContainer.size.x || posQcu.y >= rContainer.size.y || posQcu.z >= rContainer.size.z)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Cargo grid entry [$$] does not have a valid rank! Rank: [$$] Failed for parent with the entity id [$$] of the entity class [$$]",
				entryEntityId,
				rEntryRank,
				parentEntityId,
				parentClassName);
			return ECargoPackingResult::CargoGridEntryInvalidRank;
		}

		if (cachedIt == rCachedEntries.end())
		{
			const IEntityClass* pEntryClass = pClassRegistry->FindClass(rEntryClassGUID);
			if (pEntryClass == nullptr)
			{
				CIG_TRACE_ERROR(
					{ ETraceTag::Cargo },
					"Container entry class guid [$$] does not map to a valid entity class! Failed for parent with the entity id [$$] of the entity class [$$]",
					rEntryClassGUID,
					parentEntityId,
					parentClassName);
				return ECargoPackingResult::CargoGridEntryClassInvalid;
			}

			uint8 supportedFaceUpFlags = 1;
			uint32 stackingSupportFlagsPerFace = 149793u;
			const SCargoGridOccupantProperties* pOccupantProps = InventoryUtils::GetGridOccupantProperties(pEntryClass);
			if (pOccupantProps != nullptr)
			{
				supportedFaceUpFlags = static_cast<uint8>(
					(pOccupantProps->Top.faceUpwardAllowed ? (1u << 0) : 0u) |
					(pOccupantProps->Bottom.faceUpwardAllowed ? (1u << 1) : 0u) |
					(pOccupantProps->Front.faceUpwardAllowed ? (1u << 2) : 0u) |
					(pOccupantProps->Back.faceUpwardAllowed ? (1u << 3) : 0u) |
					(pOccupantProps->Right.faceUpwardAllowed ? (1u << 4) : 0u) |
					(pOccupantProps->Left.faceUpwardAllowed ? (1u << 5) : 0u));
				CRY_ASSERT(supportedFaceUpFlags < (1 << (uint8(EPackingFace::NumFaces))));

				const uint32 maskStride = static_cast<uint32>(ECargoFaceStackingSupport::COUNT);
				stackingSupportFlagsPerFace =
					((1u << static_cast<uint32>(pOccupantProps->Top.stackingSupport)) << (0u * maskStride)) |
					((1u << static_cast<uint32>(pOccupantProps->Bottom.stackingSupport)) << (1u * maskStride)) |
					((1u << static_cast<uint32>(pOccupantProps->Front.stackingSupport)) << (2u * maskStride)) |
					((1u << static_cast<uint32>(pOccupantProps->Back.stackingSupport)) << (3u * maskStride)) |
					((1u << static_cast<uint32>(pOccupantProps->Right.stackingSupport)) << (4u * maskStride)) |
					((1u << static_cast<uint32>(pOccupantProps->Left.stackingSupport)) << (5u * maskStride));
				CRY_ASSERT(stackingSupportFlagsPerFace < ((1 << (uint32(ECargoFaceStackingSupport::COUNT))) << (uint32(EPackingFace::NumFaces) * maskStride)));
			}

			Vec3_tpl<uint64> gridAlignedDimensions(ZERO);
			ContainerPacking::GridAlignItemDimensions(itemDimensions, gridAlignedDimensions);
			const SGridBox itemGridBox = SGridBox::FromSize(gridAlignedDimensions);

			CigFunction<void(SEntityCreationParams&, std::shared_ptr<IEntitySnapshot>&)> emptyCallback;
			const ContainerPacking::SItem& rNewItem = rContainer.items.emplace_back(
				INVALID_ENTITYID,
				1,
				emptyCallback,
				pEntryClass,
				INVALID_ENTITYID,
				itemGridBox,
				SCompressedYPRu8(0),
				ContainerPacking::EPackingFace::Top,
				supportedFaceUpFlags,
				stackingSupportFlagsPerFace);

			rCachedEntries.emplace_back(rEntryClassGUID, rNewItem);
		}
		else
		{
			rContainer.items.emplace_back(cachedIt->second);
		}

		ContainerPacking::SItem& rCargoEntry = rContainer.items.back();
		rCargoEntry.creationRequest.entityClassGUID = rEntryClassGUID;
		rCargoEntry.creationRequest.quantity = 1;
		rCargoEntry.creationRequest.ownerId = legalOwnerId;
		rCargoEntry.creationRequest.targetRank = rEntryRank;
		rCargoEntry.entityId = entryEntityId;
		rCargoEntry.orientation = orientation;
		rCargoEntry.upwardFace = mostUpwardFace;

		const Vec3_tpl<uint64> transformedDims = ContainerPacking::TransformDimensionsByOrientation(rCargoEntry.gridBox.GetSize(), unpackedYPR);
		const SGridBox transformedGridBox = SGridBox::FromMinAndSize(posQcu, transformedDims);
		CRY_ASSERT(transformedGridBox.GetVolume() == rCargoEntry.gridBox.GetVolume());
		CRY_ASSERT(SGridBox::FromSize(rContainer.size).ContainsBox(transformedGridBox));
		rCargoEntry.gridBox = transformedGridBox;

		return ECargoPackingResult::Success;
	}

	ECargoPackingResult AddItemToPackingPlan(
		const SInventoryContainerGridItem& rGridItem,
		const IEntityPtr pContainerEntity,
		ContainerPacking::SPackingPlan& rPackingPlan)
	{
		if (rGridItem.itemGEID == INVALID_ENTITYID)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Container item does not have a valid entityid!");
			return ECargoPackingResult::CargoGridEntryInvalidRank;
		}

		if (rGridItem.rank == kInvalidInventoryContainerItemRank)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Container item [$$] does not have a valid rank! Rank: [$$]",
				rGridItem.itemGEID,
				rGridItem.rank);
			return ECargoPackingResult::CargoGridEntryInvalidRank;
		}

		if (rGridItem.classGUID.IsZero())
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Container item [$$] has an invalid class GUID!",
				rGridItem.itemGEID);
			return ECargoPackingResult::CargoGridEntryClassInvalid;
		}

		if (!pContainerEntity)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Invalid pContainerEntity!");
			return ECargoPackingResult::CargoGridNotFound;
		}

		ContainerPacking::SContainer* pContainer = nullptr;
		for (ContainerPacking::SContainer& rCandidate : rPackingPlan.containers)
		{
			if (rCandidate.containerId == pContainerEntity.GetId())
			{
				pContainer = &rCandidate;
				break;
			}
		}

		if (pContainer == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"No matching container matched for container id [$$]!",
				pContainerEntity.GetId());
			return ECargoPackingResult::CargoGridNotFound;
		}

		Vec3_tpl<uint64> gridPos(ZERO);
		SCompressedYPRu8 orientation(0);
		InventoryUtils::ConvertRankToGridPosAndCYPR(pContainer->size, pContainer->cellSize, rGridItem.rank, gridPos, orientation);

		const Vec3_tpl<float> itemDimensions = InventoryUtils::GetGridAlignedItemDimensions(rGridItem.classGUID);
		const Vec3_tpl<double> transformedDimensions = ContainerPacking::TransformDimensionsByOrientation(Vec3_tpl<double>(itemDimensions), orientation.Unpack());
		Vec3_tpl<uint64> transformedDimensionsQCU(ZERO);
		ContainerPacking::GridAlignItemDimensions(transformedDimensions, transformedDimensionsQCU);
		const SGridBox itemGridBox = SGridBox::FromMinAndSize(gridPos, transformedDimensionsQCU);

		const IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();
		const char* containerName = pContainerEntity->GetName();

		std::vector<std::pair<CryGUID, ContainerPacking::SItem>, TempAllocator<std::pair<CryGUID, ContainerPacking::SItem>>> cachedEntries;
		cachedEntries.reserve(1);

		const ECargoPackingResult cacheResult = CacheAndCreateContainerEntry(
			pClassRegistry,
			pContainerEntity.GetId(),
			containerName,
			rGridItem.itemGEID,
			rGridItem.classGUID,
			rGridItem.legalOwnerGEID,
			transformedDimensionsQCU,
			rGridItem.rank,
			*pContainer,
			cachedEntries);
		if (cacheResult != ECargoPackingResult::Success)
		{
			return cacheResult;
		}

		CRY_ASSERT(pContainer->capacityVolumeQCU.qcu >= pContainer->currentOccupancyVolumeQCU.qcu + itemGridBox.GetVolume());
		pContainer->capacityVolumeQCU.qcu += itemGridBox.GetVolume();

		const ContainerPacking::SItem& rAddedItem = pContainer->items.back();
		const uint32 upwardSupport = rAddedItem.stackingSupportFlagsPerFace >> (3 * static_cast<uint8>(rAddedItem.upwardFace));
		const bool bBlockStackNone = (upwardSupport & (1u << static_cast<uint32>(ECargoFaceStackingSupport::StackNone))) != 0;
		const IEntityClass* pBlockSelfStackingClass = ((upwardSupport & (1u << static_cast<uint32>(ECargoFaceStackingSupport::StackSelf))) != 0)
			? rAddedItem.pEntityClass
			: nullptr;

		return SegmentFreeSpaceByBlockInsert(*pContainer, itemGridBox, EFreeSpaceInsertType::Item, bBlockStackNone, pBlockSelfStackingClass);
	}

	ECargoPackingResult RemoveItemFromPackingFromPlan(
		const EntityId itemGEID,
		const IEntityPtr pContainerEntity,
		ContainerPacking::SPackingPlan& rPackingPlan)
	{
		if (!pContainerEntity)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"Invalid pContainerEntity!");
			return ECargoPackingResult::CargoGridNotFound;
		}

		ContainerPacking::SContainer* pContainer = nullptr;
		for (ContainerPacking::SContainer& rCandidate : rPackingPlan.containers)
		{
			if (rCandidate.containerId == pContainerEntity.GetId())
			{
				pContainer = &rCandidate;
				break;
			}
		}

		if (pContainer == nullptr)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Cargo },
				"No matching container matched for container id [$$]!",
				pContainerEntity.GetId());
			return ECargoPackingResult::CargoGridNotFound;
		}

		for (std::vector<ContainerPacking::SItem>::iterator itemIt = pContainer->items.begin();
			itemIt != pContainer->items.end();
			++itemIt)
		{
			if (itemIt->entityId == itemGEID)
			{
				const SGridBox itemGridBox = itemIt->gridBox;
				pContainer->items.erase(itemIt);

				CRY_ASSERT(pContainer->currentOccupancyVolumeQCU.qcu >= itemGridBox.GetVolume());
				pContainer->currentOccupancyVolumeQCU.qcu -= itemGridBox.GetVolume();

				return MergeFreeSpacesByBlockExtract(*pContainer, itemGridBox, false, nullptr);
			}
		}

		CIG_TRACE_ERROR(
			{ ETraceTag::Cargo },
			"No matching item for item geid [$$]!",
			itemGEID);
		return ECargoPackingResult::CargoGridNotFound;
	}

	void CollectCargoGridData_Recursive(
		const std::vector<SItemPortItemParams>& rItems,
		SVehicleTestData& rOutVehicleTestData)
	{
		IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();
		for (const SItemPortItemParams& rItem : rItems)
		{
			if (rItem.itemClass.empty())
			{
				continue;
			}

			const IEntityClass* pItemClass = pClassRegistry->FindClass(rItem.itemClass.c_str());
			if (pItemClass == nullptr)
			{
				continue;
			}

			CollectCargoGridData_Recursive(rItem.items, rOutVehicleTestData);

			const SItemDefinition* pItemDef = gEnv->pGame->GetItemDefinitionByClass(pItemClass);
			if (pItemDef == nullptr || pItemDef->Type != EItemType::CargoGrid)
			{
				continue;
			}

			const SInventoryContainerComponentParams* pInvParams = pItemClass->GetComponentParams<SInventoryContainerComponentParams>(
				IInventoryContainerComponent::GetClassComponentId());
			if (pInvParams == nullptr)
			{
				continue;
			}

			const SInventoryContainerDef* pContainerDef = pInvParams->m_containerParams.GetRootStruct();
			if (pContainerDef == nullptr)
			{
				continue;
			}

			const SInventoryOpenContainerTypeDef* pOpenInvParams = pContainerDef->GetOpenInventoryParams();
			if (pOpenInvParams == nullptr)
			{
				continue;
			}

			SGridCapacityAndOccupancy gridData;
			gridData.cargoGridId = EntityId(1000000ULL + rOutVehicleTestData.cargoGridTestData.size());
			gridData.cargoGridClass = pItemClass->GetClassGUID();
			gridData.capacity = SCargoAmount(SMicroCargoUnit(pContainerDef->capacityMicroSCU));
			gridData.occupancy_Raw = SCargoAmount();
			gridData.occupancy_Effective = SCargoAmount();
			rOutVehicleTestData.gridDataAndOccupancy.push_back(gridData);

			SCargoGridTestData testGridData{ pItemClass, pInvParams, pOpenInvParams, pInvParams->m_containerParams };
			rOutVehicleTestData.cargoGridTestData.push_back(std::move(testGridData));
		}
	}

	void InitializePersistenceDataFromPackingResults(
		uint64& rEntityIdCounter,
		std::vector<ContainerPacking::SContainer>& rCargoGrids,
		std::vector<SGridCapacityAndOccupancy>& rGridCapacityAndOccupancy,
		TEntityResourceMaps& rEntityResourcesMaps,
		SCargoAmount& rEntityResourceMapsTotal)
	{
		rEntityResourcesMaps.clear();
		rEntityResourceMapsTotal = SCargoAmount();

		for (ContainerPacking::SContainer& rContainer : rCargoGrids)
		{
			std::vector<SGridCapacityAndOccupancy>::iterator it = std::find_if(
				rGridCapacityAndOccupancy.begin(),
				rGridCapacityAndOccupancy.end(),
				[&rContainer](const SGridCapacityAndOccupancy& rEntry)
				{
					return rEntry.cargoGridId == rContainer.containerId;
				});
			CRY_ASSERT(it != rGridCapacityAndOccupancy.end());

			SGridCapacityAndOccupancy& rG = *it;
			rG.containerEntries.clear();
			CRY_ASSERT(rContainer.capacityVolumeQCU.qcu >= rContainer.currentOccupancyVolumeQCU.qcu);
			rG.occupancy_Raw = QCUVolumeToCargoVolume(rContainer.currentOccupancyVolumeQCU);
			CRY_ASSERT((rContainer.items.size() > 0 && rContainer.currentOccupancyVolumeQCU.qcu > 0) || (rContainer.items.size() == 0 && rContainer.currentOccupancyVolumeQCU.qcu == 0));
			rG.occupancy_Effective = QCUVolumeToCargoVolume(SQuantizedContainerUnit(rContainer.GetEffectiveOccupancy()));

			const SGridBox cargoGridBox = SGridBox::FromMinAndSize(Vec3_tpl<uint64>(0, 0, 0), rContainer.size);
			SCargoAmount foundVolume;

			for (size_t itemIdx = 0; itemIdx < rContainer.items.size(); ++itemIdx)
			{
				ContainerPacking::SItem& rCargoEntry = rContainer.items[itemIdx];
				SInventoryContainerManagerEntry& rEntry = rG.containerEntries.emplace_back();
				rEntry.itemGEID = rCargoEntry.entityId;
				if (rEntry.itemGEID == INVALID_ENTITYID)
				{
					++rEntityIdCounter;
					rCargoEntry.entityId = EntityId(rEntityIdCounter);
					rEntry.itemGEID = rCargoEntry.entityId;
				}

				rEntry.ownerGEID = rCargoEntry.creationRequest.ownerId;
				rEntry.classGUID = rCargoEntry.creationRequest.entityClassGUID;
				rEntry.rank = rCargoEntry.creationRequest.rank;
				rEntry.itemDimensions = InventoryUtils::GetGridAlignedItemDimensions(rCargoEntry.creationRequest.entityClassGUID);

				Vec3_tpl<uint64> posQcu;
				SCompressedYPRu8 orientation;
				InventoryUtils::ConvertRankToGridPosAndCYPR(rContainer.size, rContainer.cellSize, rEntry.rank, posQcu, orientation);

				Vec3_tpl<uint64> itemDimensionsQCU;
				ContainerPacking::GridAlignItemDimensions<float>(rEntry.itemDimensions, itemDimensionsQCU);
				const SGridBox itemGridBox = SGridBox::FromMinAndSize(Vec3_tpl<uint64>(0, 0, 0), itemDimensionsQCU);
				const SGridBox transformedGridBox = SGridBox::FromMinAndSize(posQcu, ContainerPacking::RotateSizeByCYPR(itemDimensionsQCU, orientation));
				CRY_ASSERT(transformedGridBox == rCargoEntry.gridBox);
				CRY_ASSERT(transformedGridBox.GetVolume() == rCargoEntry.gridBox.GetVolume());
				CRY_ASSERT(cargoGridBox.ContainsBox(transformedGridBox));

				const uint64 itemVolume = itemDimensionsQCU.x * itemDimensionsQCU.y * itemDimensionsQCU.z;
				for (size_t v = 0; v < 8; ++v)
				{
					if (ContainerPacking::s_boxQCUSizes[v].x * ContainerPacking::s_boxQCUSizes[v].y * ContainerPacking::s_boxQCUSizes[v].z == itemVolume)
					{
						CRY_ASSERT(ContainerPacking::s_boxQCUSizes[v] == itemGridBox.GetSize());
					}
				}

				rEntry.occupancy = QCUVolumeToCargoVolume(SQuantizedContainerUnit(rCargoEntry.gridBox.GetVolume()));
				foundVolume += rEntry.occupancy;

				if (!rCargoEntry.resourceValueMap.empty())
				{
					rEntityResourcesMaps[rCargoEntry.entityId] = rCargoEntry.resourceValueMap;
					rEntityResourceMapsTotal += SCargoAmount(SMicroCargoUnit(rCargoEntry.resourceValueMap.begin()->second));
				}
				else
				{
					const IEntityClass* pResourceContainerClass = rCargoEntry.pEntityClass;
					CRY_ASSERT(pResourceContainerClass);
					if (pResourceContainerClass->HasComponent(IEntityComponentResourceContainer::GetClassComponentId()))
					{
						const SResourceContainerParams* pContainerParams = pResourceContainerClass->GetComponentParams<SResourceContainerParams>(
							IEntityComponentResourceContainer::GetClassComponentId());
						if (pContainerParams != nullptr && !pContainerParams->defaultComposition.empty())
						{
							TResourceValueMap valueMap;
							valueMap.reserve(pContainerParams->defaultComposition.size());
							SResourceContainerInitArgs initArgs;
							initArgs.pResourceContainerParams = pContainerParams;
							initArgs.entityId = INVALID_ENTITYID;
							initArgs.generateRandomQuality = false;
							ResourceContainerUtilities::GenerateValueMapFromDefaultComposition(initArgs, valueMap);
							rEntityResourcesMaps[rCargoEntry.entityId] = valueMap;
							rEntityResourceMapsTotal += SCargoAmount(SMicroCargoUnit(valueMap.begin()->second));
						}
					}
				}
			}

			CRY_ASSERT(rG.occupancy_Raw == foundVolume);
		}
	}

	void LogTestResults(
		SVehicleTestResults& rTestResults,
		const CryStringT<char>& rExtraMetadata,
		CryStringT<char>& rTestLog)
	{
		CRY_ASSERT(rTestResults.subPassResults.size() > 0);
		CRY_ASSERT(rTestResults.numTestsSucceeded + rTestResults.numTestsFailed == rTestResults.subPassResults.size());

		double avgDurationMS = 0.0;
		for (const SVehicleTestResult& rPass : rTestResults.subPassResults)
		{
			avgDurationMS += rPass.testDurationMS;
		}
		if (!rTestResults.subPassResults.empty())
		{
			avgDurationMS /= static_cast<double>(rTestResults.subPassResults.size());
		}

		const char* pLongestName = "(None)";
		double longestDurationMS = 0.0;
		if (rTestResults.longestSuccessfulTest.pVehicleTestData != nullptr)
		{
			pLongestName = rTestResults.longestSuccessfulTest.pVehicleTestData->pVehicleClass->GetName();
			longestDurationMS = rTestResults.longestSuccessfulTest.testDurationMS;
		}

		const char* pShortestName = "(None)";
		double shortestDurationMS = 0.0;
		if (rTestResults.shortestSuccessfulTest.pVehicleTestData != nullptr)
		{
			pShortestName = rTestResults.shortestSuccessfulTest.pVehicleTestData->pVehicleClass->GetName();
			shortestDurationMS = rTestResults.shortestSuccessfulTest.testDurationMS;
		}

		std::sort(
			rTestResults.subPassResults.begin(),
			rTestResults.subPassResults.end(),
			[](const SVehicleTestResult& rA, const SVehicleTestResult& rB)
			{
				return rA.testDurationMS < rB.testDurationMS;
			});

		double medianDurationMS = 0.0;
		if (!rTestResults.subPassResults.empty())
		{
			medianDurationMS = rTestResults.subPassResults[rTestResults.subPassResults.size() / 2].testDurationMS;
		}

		const size_t longLen = strlen(pLongestName);
		const size_t shortLen = strlen(pShortestName);
		const size_t maxLen = longLen > shortLen ? longLen : shortLen;

		CryStackStringT<char, 512> padAvg;
		padAvg.reserve(maxLen);
		for (size_t i = 0; i < maxLen; ++i)
		{
			padAvg += " ";
		}

		CryStackStringT<char, 512> padLong;
		padLong.reserve(maxLen - longLen);
		for (size_t i = 0; i < maxLen - longLen; ++i)
		{
			padLong += " ";
		}

		CryStackStringT<char, 512> padShort;
		padShort.reserve(maxLen - shortLen);
		for (size_t i = 0; i < maxLen - shortLen; ++i)
		{
			padShort += " ";
		}

		CryStringT<char> formatted;
		formatted.Format(
			"----------------------------------------\n"
			"- %s:\n"
			"- Results: %zu / %zu Passed\n"
			"%s- Median Successful Test:   %s %.4f ms\n"
			"- Avg Successful Test:      %s %.4f ms\n"
			"- Longest Successful Test:  %s%s %.4f ms\n"
			"- Shortest Successful Test: %s%s %.4f ms\n"
			"----------------------------------------\n",
			rTestResults.testName,
			rTestResults.numTestsSucceeded,
			rTestResults.numTestsSucceeded + rTestResults.numTestsFailed,
			rExtraMetadata.c_str(),
			padAvg.c_str(),
			medianDurationMS,
			padAvg.c_str(),
			avgDurationMS,
			pLongestName,
			padLong.c_str(),
			longestDurationMS,
			pShortestName,
			padShort.c_str(),
			shortestDurationMS);

		rTestLog.append("\n");
		rTestLog.append(formatted);
	}

	template <typename TTestFn>
	static void RecordTimedVehiclePass(
		const SVehicleTestData& rVehicleData,
		SVehicleTestResults& rTestResults,
		TTestFn&& testFn)
	{
		const uint64 startTick = __rdtsc();
		const EPackingUnitTestResult passResult = testFn();
		const uint64 endTick = __rdtsc();
		CRY_ASSERT(endTick >= startTick);

		const double durationMS = gEnv->pCigProfile->TicksToMS(endTick - startTick);
		SVehicleTestResult subResult;
		subResult.pVehicleTestData = &rVehicleData;
		subResult.testDurationMS = durationMS;
		subResult.testResult = passResult;
		rTestResults.subPassResults.push_back(subResult);

		if (passResult != ePTR_Success)
		{
			++rTestResults.numTestsFailed;
			rTestResults.overallTestResult = passResult;
		}
		else
		{
			++rTestResults.numTestsSucceeded;
			if (durationMS > rTestResults.longestSuccessfulTest.testDurationMS)
			{
				rTestResults.longestSuccessfulTest = rTestResults.subPassResults.back();
			}
			if (durationMS < rTestResults.shortestSuccessfulTest.testDurationMS)
			{
				rTestResults.shortestSuccessfulTest = rTestResults.subPassResults.back();
			}
		}
	}

	static void AccumulateContainerMetrics(
		const ContainerPacking::SPackingPlan& rPackingPlan,
		const IEntityClass* pVehicleClass,
		uint64& rLargestNumFreeSpaces,
		const char*& rLargestNumFreeSpacesName,
		uint64& rLargestNumEntries,
		const char*& rLargestNumEntriesName,
		uint64& totalNumFreeSpaces,
		uint64& totalNumEntries,
		std::vector<uint64>& rNumFreeSpaces,
		std::vector<uint64>& rNumEntries,
		uint64& rNumOccupiedPasses)
	{
		for (const ContainerPacking::SContainer& rContainer : rPackingPlan.containers)
		{
			if (rContainer.GetEffectiveOccupancy() == 0)
			{
				continue;
			}

			const uint64 freeCount = rContainer.availableFreeSpaces.size();
			const uint64 entryCount = rContainer.items.size();
			if (freeCount > rLargestNumFreeSpaces)
			{
				rLargestNumFreeSpaces = freeCount;
				rLargestNumFreeSpacesName = pVehicleClass->GetName();
			}
			if (entryCount > rLargestNumEntries)
			{
				rLargestNumEntries = entryCount;
				rLargestNumEntriesName = pVehicleClass->GetName();
			}

			CRY_ASSERT((0xffffffffffffffffui64 - totalNumFreeSpaces) > rContainer.availableFreeSpaces.size());
			totalNumFreeSpaces += rContainer.availableFreeSpaces.size();
			CRY_ASSERT((0xffffffffffffffffui64 - totalNumEntries) > rContainer.items.size());
			totalNumEntries += rContainer.items.size();

			if (freeCount != 0)
			{
				rNumFreeSpaces.push_back(freeCount);
			}
			rNumEntries.push_back(entryCount);
			++rNumOccupiedPasses;
		}
	}

	static CryStringT<char> FormatFreeSpacesMetadataLog(
		uint64 largestNumFreeSpaces,
		const char* pLargestNumFreeSpacesName,
		uint64 largestNumEntries,
		const char* pLargestNumEntriesName,
		uint64 totalNumFreeSpaces,
		uint64 totalNumEntries,
		std::vector<uint64>& rNumFreeSpaces,
		std::vector<uint64>& rNumEntries,
		uint64 numOccupiedPasses)
	{
		uint64 medianFreeSpaces = 0;
		if (!rNumFreeSpaces.empty())
		{
			std::sort(rNumFreeSpaces.begin(), rNumFreeSpaces.end());
			medianFreeSpaces = rNumFreeSpaces[rNumFreeSpaces.size() / 2];
		}

		uint64 medianEntries = 0;
		if (!rNumEntries.empty())
		{
			std::sort(rNumEntries.begin(), rNumEntries.end());
			medianEntries = rNumEntries[rNumEntries.size() / 2];
		}

		const double avgFreeSpaces = static_cast<double>(totalNumFreeSpaces) / static_cast<double>(numOccupiedPasses);
		const double avgEntries = static_cast<double>(totalNumEntries) / static_cast<double>(numOccupiedPasses);

		CryStringT<char> metaLog;
		metaLog.Format(
			"- Largest # of Free Spaces %zu -> %s\n"
			"- Median  # of Free Spaces %zu\n"
			"- Average # of Free Spaces %.2f\n"
			"- Largest # of Entries     %zu -> %s\n"
			"- Median  # of Entries     %zu\n"
			"- Average # of Entries     %.2f\n",
			largestNumFreeSpaces,
			pLargestNumFreeSpacesName,
			medianFreeSpaces,
			avgFreeSpaces,
			largestNumEntries,
			pLargestNumEntriesName,
			medianEntries,
			avgEntries);
		return metaLog;
	}

	EPackingUnitTestResult RunVehicleFullLoadPackingTest(
		const CryGUID& testResourceGUID,
		const std::vector<SVehicleTestData>& vehicleTestData,
		CryStringT<char>& rTestLog,
		CryStackStringT<char, 512>& rErrorText)
	{
		(void)rErrorText;
		SVehicleTestResults vehicleFullLoadTestResults("Vehicle Full Load Tests");
		vehicleFullLoadTestResults.subPassResults.reserve(vehicleTestData.size());

		std::vector<ICargoSystem::SResourceQuantityEntry> addedResources;
		ICargoSystem::SResourceQuantityEntry resourceEntry;
		resourceEntry.resourceInstance.m_materialId = testResourceGUID;
		resourceEntry.resourceInstance.m_quality = Crafting::SMaterialQuality();
		resourceEntry.quantity = SCargoAmount();
		addedResources.push_back(resourceEntry);

		ContainerPacking::SPackingPlan packingPlan;
		for (size_t i = 0; i < vehicleTestData.size(); ++i)
		{
			const SVehicleTestData& rVehicleData = vehicleTestData[i];
			const EntityId parentEntityId(1000ULL + i);
			const EntityId legalOwnerId(10000ULL + i);

			addedResources[0].quantity = SCargoAmount();
			packingPlan.containers.clear();
			packingPlan.initState = ContainerPacking::SPackingPlan::EInitializationState::Uninitialized;

			for (const SCargoGridTestData& rGridData : rVehicleData.cargoGridTestData)
			{
				const SInventoryContainerDef* pContainerDef = rGridData.containerParamsRecord.GetRootStruct();
				addedResources[0].quantity += SCargoAmount(SMicroCargoUnit(pContainerDef->capacityMicroSCU));
			}

			if (addedResources[0].quantity.GetMicroCargoUnits() == 0)
			{
				continue;
			}

			RecordTimedVehiclePass(
				rVehicleData,
				vehicleFullLoadTestResults,
				[&]() -> EPackingUnitTestResult
				{
					const ECargoPackingResult result = GeneratePackedResourceRequests(
						legalOwnerId,
						parentEntityId,
						rVehicleData.pVehicleClass,
						rVehicleData.gridDataAndOccupancy,
						addedResources,
						eRPF_ForceResourceMapGeneration,
						packingPlan);
					return result == ECargoPackingResult::Success ? ePTR_Success : ePTR_VehicleFullLoadTestFailed;
				});
		}

		LogTestResults(vehicleFullLoadTestResults, CryStringT<char>(), rTestLog);
		return vehicleFullLoadTestResults.overallTestResult;
	}

	EPackingUnitTestResult RunMixedResourcesPackingTest(
		const std::vector<CryGUID>& testResources,
		const std::vector<SVehicleTestData>& vehicleTestData,
		CryStringT<char>& rTestLog,
		CryStackStringT<char, 512>& rErrorText)
	{
		(void)rErrorText;
		SVehicleTestResults mixedResourcesTestResults("Mixed Resources Tests");
		mixedResourcesTestResults.subPassResults.reserve(vehicleTestData.size());

		std::vector<ICargoSystem::SResourceQuantityEntry> addedResources;
		ContainerPacking::SPackingPlan packingPlan;

		for (size_t i = 0; i < vehicleTestData.size(); ++i)
		{
			const SVehicleTestData& rVehicleData = vehicleTestData[i];
			const EntityId parentEntityId(1000ULL + i);
			const EntityId legalOwnerId(10000ULL + i);

			addedResources.clear();
			CMTRand_int32 rndGen;
			rndGen.seed(static_cast<uint32>(i));

			packingPlan.containers.clear();
			packingPlan.initState = ContainerPacking::SPackingPlan::EInitializationState::Uninitialized;

			SCargoAmount maxLoad;
			for (const SCargoGridTestData& rGridData : rVehicleData.cargoGridTestData)
			{
				const SInventoryContainerDef* pContainerDef = rGridData.containerParamsRecord.GetRootStruct();
				maxLoad += SCargoAmount(SMicroCargoUnit(pContainerDef->capacityMicroSCU));
			}

			if (maxLoad.GetMicroCargoUnits() == 0)
			{
				continue;
			}

			uint64 remainingLoadSCU = static_cast<uint64>(maxLoad.GetMicroCargoUnits() / MICRO_TO_SCU);
			while (remainingLoadSCU != 0)
			{
				const uint64 rand1 = (static_cast<uint64>(rndGen.rand_int32()) << 32) | static_cast<uint64>(rndGen.rand_int32());
				uint64 load = remainingLoadSCU;
				if ((2ULL * (rand1 % remainingLoadSCU)) / 3ULL + 1ULL < remainingLoadSCU)
				{
					const uint64 rand2 = (static_cast<uint64>(rndGen.rand_int32()) << 32) | static_cast<uint64>(rndGen.rand_int32());
					load = (2ULL * (rand2 % remainingLoadSCU)) / 3ULL + 1ULL;
					CRY_ASSERT(remainingLoadSCU >= load);
				}
				remainingLoadSCU -= load;

				const uint64 randResource = (static_cast<uint64>(rndGen.rand_int32()) << 32) | static_cast<uint64>(rndGen.rand_int32());
				const size_t resourceIdx = static_cast<size_t>(randResource % testResources.size());

				ICargoSystem::SResourceQuantityEntry entry;
				entry.resourceInstance.m_materialId = testResources[resourceIdx];
				entry.resourceInstance.m_quality = Crafting::SMaterialQuality();
				entry.quantity = SCargoAmount(SMicroCargoUnit(static_cast<int64>(load * MICRO_TO_SCU)));
				addedResources.push_back(entry);
			}

			RecordTimedVehiclePass(
				rVehicleData,
				mixedResourcesTestResults,
				[&]() -> EPackingUnitTestResult
				{
					const ECargoPackingResult result = GeneratePackedResourceRequests(
						legalOwnerId,
						parentEntityId,
						rVehicleData.pVehicleClass,
						rVehicleData.gridDataAndOccupancy,
						addedResources,
						eRPF_ForceResourceMapGeneration,
						packingPlan);
					return result == ECargoPackingResult::Success ? ePTR_Success : ePTR_MixedResourcesTestFailed;
				});
		}

		LogTestResults(mixedResourcesTestResults, CryStringT<char>(), rTestLog);
		return mixedResourcesTestResults.overallTestResult;
	}

	EPackingUnitTestResult RunVehicleAllPartialLoadsPackingTest(
		const CryGUID& testResourceGUID,
		const std::vector<SVehicleTestData>& vehicleTestData,
		CryStringT<char>& rTestLog,
		CryStackStringT<char, 512>& rErrorText)
	{
		(void)rErrorText;
		SVehicleTestResults vehicleAllPartialLoadsTestResults("Vehicle All Partial Loads Tests");
		vehicleAllPartialLoadsTestResults.subPassResults.reserve(vehicleTestData.size());

		uint64 largestNumFreeSpaces = 0;
		const char* largestNumFreeSpacesName = "(unknown)";
		uint64 largestNumEntries = 0;
		const char* largestNumEntriesName = "(unknown)";
		uint64 totalNumFreeSpaces = 0;
		uint64 totalNumEntries = 0;
		uint64 numOccupiedPasses = 0;
		std::vector<uint64> numFreeSpaces;
		std::vector<uint64> numEntries;

		std::vector<ICargoSystem::SResourceQuantityEntry> addedResources;
		ICargoSystem::SResourceQuantityEntry entry;
		entry.resourceInstance.m_materialId = testResourceGUID;
		entry.resourceInstance.m_quality = Crafting::SMaterialQuality();
		entry.quantity = SCargoAmount();
		addedResources.push_back(entry);

		ContainerPacking::SPackingPlan packingPlan;
		for (size_t i = 0; i < vehicleTestData.size(); ++i)
		{
			const SVehicleTestData& rVehicleData = vehicleTestData[i];
			const EntityId parentEntityId(1000ULL + i);
			const EntityId legalOwnerId(10000ULL + i);

			SCargoAmount maxLoad;
			addedResources[0].quantity = SCargoAmount();
			for (const SCargoGridTestData& rGridData : rVehicleData.cargoGridTestData)
			{
				const SInventoryContainerDef* pContainerDef = rGridData.containerParamsRecord.GetRootStruct();
				maxLoad += SCargoAmount(SMicroCargoUnit(pContainerDef->capacityMicroSCU));
			}

			if (maxLoad.GetMicroCargoUnits() == 0)
			{
				continue;
			}

			RecordTimedVehiclePass(
				rVehicleData,
				vehicleAllPartialLoadsTestResults,
				[&]() -> EPackingUnitTestResult
				{
					ECargoPackingResult lastResult = ECargoPackingResult::Success;
					for (SCargoAmount scu = SCargoAmount(SMicroCargoUnit(MICRO_TO_SCU));
						scu.GetMicroCargoUnits() <= maxLoad.GetMicroCargoUnits();
						scu += SCargoAmount(SMicroCargoUnit(MICRO_TO_SCU)))
					{
						addedResources[0].quantity = scu;
						packingPlan.containers.clear();
						packingPlan.initState = ContainerPacking::SPackingPlan::EInitializationState::Uninitialized;

						const ECargoPackingResult result = GeneratePackedResourceRequests(
							legalOwnerId,
							parentEntityId,
							rVehicleData.pVehicleClass,
							rVehicleData.gridDataAndOccupancy,
							addedResources,
							eRPF_None,
							packingPlan);
						if (result != ECargoPackingResult::Success)
						{
							lastResult = result;
						}
						else
						{
							AccumulateContainerMetrics(
								packingPlan,
								rVehicleData.pVehicleClass,
								largestNumFreeSpaces,
								largestNumFreeSpacesName,
								largestNumEntries,
								largestNumEntriesName,
								totalNumFreeSpaces,
								totalNumEntries,
								numFreeSpaces,
								numEntries,
								numOccupiedPasses);
						}
					}

					return lastResult == ECargoPackingResult::Success ? ePTR_Success : ePTR_VehicleAllPartialLoadsTestFailed;
				});
		}

		const CryStringT<char> freeSpacesLog = FormatFreeSpacesMetadataLog(
			largestNumFreeSpaces,
			largestNumFreeSpacesName,
			largestNumEntries,
			largestNumEntriesName,
			totalNumFreeSpaces,
			totalNumEntries,
			numFreeSpaces,
			numEntries,
			numOccupiedPasses);
		LogTestResults(vehicleAllPartialLoadsTestResults, freeSpacesLog, rTestLog);
		return vehicleAllPartialLoadsTestResults.overallTestResult;
	}

	EPackingUnitTestResult RunNonSCULoadPackingTest(
		const std::vector<const IEntityClass*>& packableEntityClasses,
		const std::vector<SVehicleTestData>& vehicleTestData,
		CryStringT<char>& rTestLog,
		CryStackStringT<char, 512>& rErrorText)
	{
		(void)rErrorText;
		SVehicleTestResults nonSCULoadTestResults("Non-SCU Load Tests");
		nonSCULoadTestResults.subPassResults.reserve(vehicleTestData.size());

		uint64 largestNumFreeSpaces = 0;
		const char* largestNumFreeSpacesName = "(unknown)";
		uint64 largestNumEntries = 0;
		const char* largestNumEntriesName = "(unknown)";
		uint64 totalNumFreeSpaces = 0;
		uint64 totalNumEntries = 0;
		uint64 numOccupiedPasses = 0;
		std::vector<uint64> numFreeSpaces;
		std::vector<uint64> numEntries;

		std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> addedItems;
		addedItems.reserve(4096);
		std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> addedItemsCpy;
		addedItemsCpy.reserve(4096);

		ContainerPacking::SPackingPlan packingPlan;
		for (size_t i = 0; i < vehicleTestData.size(); ++i)
		{
			const SVehicleTestData& rVehicleData = vehicleTestData[i];
			const EntityId parenEntityId(1000ULL + i);
			const EntityId legalOwnerId(10000ULL + i);

			SCargoAmount maxLoad;
			addedItems.clear();
			for (const SCargoGridTestData& rGridData : rVehicleData.cargoGridTestData)
			{
				const SInventoryContainerDef* pContainerDef = rGridData.containerParamsRecord.GetRootStruct();
				maxLoad += SCargoAmount(SMicroCargoUnit(pContainerDef->capacityMicroSCU));
			}

			if (maxLoad.GetMicroCargoUnits() == 0)
			{
				continue;
			}

			std::vector<SGridCapacityAndOccupancy> gridDataAndOccupancy = rVehicleData.gridDataAndOccupancy;
			CMTRand_int32 rndGen;
			rndGen.seed(static_cast<uint32>(i));

			packingPlan.containers.clear();
			packingPlan.initState = ContainerPacking::SPackingPlan::EInitializationState::Uninitialized;
			InitializePackingPlanFromGridAndOccupancyVec(
				parenEntityId,
				rVehicleData.pVehicleClass,
				gridDataAndOccupancy,
				packingPlan,
				ePIF_GenerateFreeSpaces);

			uint64 maxZ = 0;
			for (const ContainerPacking::SContainer& rContainer : packingPlan.containers)
			{
				if (rContainer.size.z > maxZ)
				{
					maxZ = rContainer.size.z;
				}
			}
			const SCargoAmount escapeVolume = QCUVolumeToCargoVolume(SQuantizedContainerUnit(15625ULL * maxZ));

			RecordTimedVehiclePass(
				rVehicleData,
				nonSCULoadTestResults,
				[&]() -> EPackingUnitTestResult
				{
					ECargoPackingResult packingResults = ECargoPackingResult::Success;
					SCargoAmount remainingSCU = maxLoad;
					while (remainingSCU.GetMicroCargoUnits() > escapeVolume.GetMicroCargoUnits())
					{
						if (packingResults != ECargoPackingResult::Success)
						{
							break;
						}

						SCargoAmount packableOccupancy(SMicroCargoUnit(INT64_MAX));
						const IEntityClass* pPackedEntityClass = nullptr;
						while (true)
						{
							const uint64 randIdx = ((static_cast<uint64>(rndGen.rand_int32()) << 32) | static_cast<uint64>(rndGen.rand_int32())) % packableEntityClasses.size();
							pPackedEntityClass = packableEntityClasses[static_cast<size_t>(randIdx)];
							Vec3_tpl<uint64> gridAlignedDimensions;
							InventoryUtils::GetGridAlignedItemDimensions(pPackedEntityClass, gridAlignedDimensions);

							bool bHasFreeSpaces = false;
							bool bFits = false;
							for (const ContainerPacking::SContainer& rContainer : packingPlan.containers)
							{
								if (!rContainer.availableFreeSpaces.empty())
								{
									bHasFreeSpaces = true;
								}
								for (const ContainerPacking::SFreeSpace& rFreeSpace : rContainer.availableFreeSpaces)
								{
									const Vec3_tpl<uint64> freeSize = rFreeSpace.gridBox.GetSize();
									if (freeSize.x >= gridAlignedDimensions.x
										&& freeSize.y >= gridAlignedDimensions.y
										&& freeSize.z >= gridAlignedDimensions.z)
									{
										packableOccupancy = QCUVolumeToCargoVolume(SQuantizedContainerUnit(
											gridAlignedDimensions.x * gridAlignedDimensions.y * gridAlignedDimensions.z));
										bFits = true;
										break;
									}
								}
								if (bFits)
								{
									break;
								}
							}

							if (bFits)
							{
								break;
							}
							CRY_ASSERT(bHasFreeSpaces);
						}

						CRY_ASSERT(pPackedEntityClass != nullptr);
						CRY_ASSERT(packableOccupancy > 0);
						CRY_ASSERT(remainingSCU >= packableOccupancy);
						CRY_ASSERT(remainingSCU > escapeVolume);

						addedItems.emplace_back();
						const ECreatePackingItemResult createResult = ContainerPacking::CreatePackingItem(
							legalOwnerId,
							pPackedEntityClass->GetClassGUID(),
							1,
							addedItems.back());
						addedItems.back().entityId = EntityId(addedItems.size());
						CRY_ASSERT(createResult == ECreatePackingItemResult::Success);
						CRY_ASSERT(addedItems.back().pEntityClass == pPackedEntityClass);

						addedItemsCpy = addedItems;
						packingPlan.containers.clear();
						packingPlan.initState = ContainerPacking::SPackingPlan::EInitializationState::Uninitialized;
						gridDataAndOccupancy = rVehicleData.gridDataAndOccupancy;

						const ECargoPackingResult initResult = InitializePackingPlanFromGridAndOccupancyVec(
							parenEntityId,
							rVehicleData.pVehicleClass,
							gridDataAndOccupancy,
							packingPlan,
							ePIF_GenerateFreeSpaces);
						CRY_ASSERT(initResult == ECargoPackingResult::Success);

						packingResults = GenerateCargoPackingPlan(addedItemsCpy, packingPlan);
						CRY_ASSERT(ValidateCargoGrids(packingPlan.containers, ALL_VALIDATION));
						if (packingResults != ECargoPackingResult::Success)
						{
							continue;
						}

						CRY_ASSERT(addedItems.size() == addedItemsCpy.size());
						uint64 requestedAddedVolume = 0;
						for (const ContainerPacking::SItem& rAddedItem : addedItemsCpy)
						{
							CRY_ASSERT(rAddedItem.creationRequest.quantity == 0);
							bool bFound = false;
							for (const ContainerPacking::SContainer& rContainer : packingPlan.containers)
							{
								for (const ContainerPacking::SItem& rPlacedItem : rContainer.items)
								{
									if (rPlacedItem.entityId == rAddedItem.entityId)
									{
										bFound = true;
										requestedAddedVolume += rAddedItem.gridBox.GetVolume();
										break;
									}
								}
							}
							CRY_ASSERT(bFound);
						}

						const uint64 numRequestedItems = addedItems.size();
						const SCargoAmount previousRemainingSCU = remainingSCU;
						uint64 numAddedItems = 0;
						uint64 addedVolume = 0;
						bool bHasFreeSpaces = false;
						remainingSCU = SCargoAmount();

						for (const ContainerPacking::SContainer& rContainer : packingPlan.containers)
						{
							remainingSCU += QCUVolumeToCargoVolume(SQuantizedContainerUnit(rContainer.GetRemainingCapacity()));
							addedVolume += rContainer.currentOccupancyVolumeQCU.qcu;
							numAddedItems += rContainer.items.size();
							bHasFreeSpaces |= !rContainer.availableFreeSpaces.empty();
						}

						CRY_ASSERT(remainingSCU == SCargoAmount() || bHasFreeSpaces);
						CRY_ASSERT(previousRemainingSCU > remainingSCU);
						const SCargoAmount consumedSCU = previousRemainingSCU - remainingSCU;
						CRY_ASSERT(consumedSCU >= packableOccupancy);
						CRY_ASSERT(numRequestedItems == numAddedItems);
						CRY_ASSERT(requestedAddedVolume == addedVolume);

						AccumulateContainerMetrics(
							packingPlan,
							rVehicleData.pVehicleClass,
							largestNumFreeSpaces,
							largestNumFreeSpacesName,
							largestNumEntries,
							largestNumEntriesName,
							totalNumFreeSpaces,
							totalNumEntries,
							numFreeSpaces,
							numEntries,
							numOccupiedPasses);
					}

					if (packingResults != ECargoPackingResult::Success)
					{
						CRY_ASSERT(packingResults == ECargoPackingResult::Success);
						return ePTR_NonSCULoadTestFailed;
					}
					return ePTR_Success;
				});
		}

		const CryStringT<char> freeSpacesLog = FormatFreeSpacesMetadataLog(
			largestNumFreeSpaces,
			largestNumFreeSpacesName,
			largestNumEntries,
			largestNumEntriesName,
			totalNumFreeSpaces,
			totalNumEntries,
			numFreeSpaces,
			numEntries,
			numOccupiedPasses);
		LogTestResults(nonSCULoadTestResults, freeSpacesLog, rTestLog);
		return nonSCULoadTestResults.overallTestResult;
	}

	EPackingUnitTestResult RunAccumulatedLoadPackingTest(
		const CryGUID& testResourceGUID,
		const std::vector<SVehicleTestData>& vehicleTestData,
		CryStringT<char>& rTestLog,
		CryStackStringT<char, 512>& rErrorText)
	{
		(void)rErrorText;
		SVehicleTestResults accumulatedLoadTestResults("Accumulated Load Tests");
		accumulatedLoadTestResults.subPassResults.reserve(vehicleTestData.size());

		uint64 largestNumFreeSpaces = 0;
		const char* largestNumFreeSpacesName = "(unknown)";
		uint64 largestNumEntries = 0;
		const char* largestNumEntriesName = "(unknown)";
		uint64 totalNumFreeSpaces = 0;
		uint64 totalNumEntries = 0;
		uint64 numOccupiedPasses = 0;
		std::vector<uint64> numFreeSpaces;
		std::vector<uint64> numEntries;

		std::vector<ICargoSystem::SResourceQuantityEntry> addedResources;
		ICargoSystem::SResourceQuantityEntry entry;
		entry.resourceInstance.m_materialId = testResourceGUID;
		entry.resourceInstance.m_quality = Crafting::SMaterialQuality();
		entry.quantity = SCargoAmount();
		addedResources.push_back(entry);

		ContainerPacking::SPackingPlan packingPlan;
		for (size_t i = 0; i < vehicleTestData.size(); ++i)
		{
			const SVehicleTestData& rVehicleData = vehicleTestData[i];
			const EntityId parenEntityId(1000ULL + i);
			const EntityId legalOwnerId(10000ULL + i);

			SCargoAmount maxLoad;
			addedResources[0].quantity = SCargoAmount();
			for (const SCargoGridTestData& rGridData : rVehicleData.cargoGridTestData)
			{
				const SInventoryContainerDef* pContainerDef = rGridData.containerParamsRecord.GetRootStruct();
				maxLoad += SCargoAmount(SMicroCargoUnit(pContainerDef->capacityMicroSCU));
			}

			if (maxLoad.GetMicroCargoUnits() == 0)
			{
				continue;
			}

			CRY_ASSERT(maxLoad.GetMicroCargoUnits() % MICRO_TO_SCU == 0);
			SCargoAmount increment(SStandardCargoUnit(1));
			std::vector<SGridCapacityAndOccupancy> gridDataAndOccupancy = rVehicleData.gridDataAndOccupancy;
			CMTRand_int32 rndGen;
			rndGen.seed(static_cast<uint32>(i));
			uint64 entityIdCounter = 0;

			RecordTimedVehiclePass(
				rVehicleData,
				accumulatedLoadTestResults,
				[&]() -> EPackingUnitTestResult
				{
					ECargoPackingResult packingResult = ECargoPackingResult::Success;
					SCargoAmount remainingSCU = maxLoad;
					SCargoAmount accumulatedLoad;

					while (remainingSCU.GetMicroCargoUnits() > 0)
					{
						const double remSCUDouble = remainingSCU.GetFlooredStandardCargoUnits();
						const float randFloat = rndGen.GenerateFloat();
						const double scaled = std::pow(static_cast<double>(randFloat), 2.0) * remSCUDouble;
						const double clamped = std::ceil(scaled > 1.0 ? scaled : 1.0);
						increment = SCargoAmount(SStandardCargoUnit(SStandardCargoUnit(clamped).GetFlooredStandardCargoUnits()));
						if (remainingSCU < increment)
						{
							increment = remainingSCU;
						}

						CRY_ASSERT(increment.GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						CRY_ASSERT(increment > 0);
						CRY_ASSERT(remainingSCU >= increment);
						CRY_ASSERT(remainingSCU > 0);

						remainingSCU -= increment;
						CRY_ASSERT(remainingSCU .GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						accumulatedLoad += increment;
						CRY_ASSERT(accumulatedLoad .GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						CRY_ASSERT(accumulatedLoad <= maxLoad);

						addedResources[0].quantity = increment;
						packingPlan = ContainerPacking::SPackingPlan();

						const ECargoPackingResult res = GeneratePackedResourceRequests(
							legalOwnerId,
							parenEntityId,
							rVehicleData.pVehicleClass,
							gridDataAndOccupancy,
							addedResources,
							eRPF_None,
							packingPlan);
						if (res != ECargoPackingResult::Success)
						{
							packingResult = res;
						}
						else
						{
							AccumulateContainerMetrics(
								packingPlan,
								rVehicleData.pVehicleClass,
								largestNumFreeSpaces,
								largestNumFreeSpacesName,
								largestNumEntries,
								largestNumEntriesName,
								totalNumFreeSpaces,
								totalNumEntries,
								numFreeSpaces,
								numEntries,
								numOccupiedPasses);
						}

						TEntityResourceMaps entityResourcesMaps;
						SCargoAmount entityResourceMapsTotal;
						InitializePersistenceDataFromPackingResults(
							entityIdCounter,
							packingPlan.containers,
							gridDataAndOccupancy,
							entityResourcesMaps,
							entityResourceMapsTotal);
					}

					if (packingResult != ECargoPackingResult::Success)
					{
						return ePTR_AccumulatedLoadTestFailed;
					}

					CRY_ASSERT(accumulatedLoad == maxLoad);
					CRY_ASSERT(remainingSCU == 0);

					int64 foundLoad = 0;
					for (const SGridCapacityAndOccupancy& rG : gridDataAndOccupancy)
					{
						foundLoad += rG.occupancy_Raw.GetMicroCargoUnits();
					}
					CRY_ASSERT(foundLoad == maxLoad.GetMicroCargoUnits());
					if (foundLoad != maxLoad.GetMicroCargoUnits())
					{
						return ePTR_AccumulatedLoadTestFailed;
					}

					for (const ContainerPacking::SContainer& rContainer : packingPlan.containers)
					{
						CRY_ASSERT(rContainer.availableFreeSpaces.empty());
						if (!rContainer.availableFreeSpaces.empty())
						{
							return ePTR_AccumulatedLoadTestFailed;
						}
					}

					return ePTR_Success;
				});
		}

		const CryStringT<char> freeSpacesLog = FormatFreeSpacesMetadataLog(
			largestNumFreeSpaces,
			largestNumFreeSpacesName,
			largestNumEntries,
			largestNumEntriesName,
			totalNumFreeSpaces,
			totalNumEntries,
			numFreeSpaces,
			numEntries,
			numOccupiedPasses);
		LogTestResults(accumulatedLoadTestResults, freeSpacesLog, rTestLog);
		return accumulatedLoadTestResults.overallTestResult;
	}

	EPackingUnitTestResult RunUnPackAndRepackPackingTest(
		const CryGUID& testResourceGUID,
		const std::vector<SVehicleTestData>& vehicleTestData,
		CryStringT<char>& rTestLog,
		CryStackStringT<char, 512>& rErrorText)
	{
		(void)rErrorText;
		SVehicleTestResults unpackAndRepackTestResults("Unpack and Repack Tests");
		unpackAndRepackTestResults.subPassResults.reserve(vehicleTestData.size());

		uint64 largestNumFreeSpaces = 0;
		const char* largestNumFreeSpacesName = "(unknown)";
		uint64 largestNumEntries = 0;
		const char* largestNumEntriesName = "(unknown)";
		uint64 totalNumFreeSpaces = 0;
		uint64 totalNumEntries = 0;
		uint64 numOccupiedPasses = 0;
		std::vector<uint64> numFreeSpaces;
		std::vector<uint64> numEntries;

		std::vector<ICargoSystem::SResourceQuantityEntry> addedResources;
		ICargoSystem::SResourceQuantityEntry entry;
		entry.resourceInstance.m_materialId = testResourceGUID;
		entry.resourceInstance.m_quality = Crafting::SMaterialQuality();
		entry.quantity = SCargoAmount();
		addedResources.push_back(entry);

		ContainerPacking::SPackingPlan packingPlan;
		for (size_t i = 0; i < vehicleTestData.size(); ++i)
		{
			const SVehicleTestData& rVehicleData = vehicleTestData[i];
			const EntityId parenEntityId(1000ULL + i);
			const EntityId legalOwnerId(10000ULL + i);

			SCargoAmount maxLoad;
			addedResources[0].quantity = SCargoAmount();
			for (const SCargoGridTestData& rGridData : rVehicleData.cargoGridTestData)
			{
				const SInventoryContainerDef* pContainerDef = rGridData.containerParamsRecord.GetRootStruct();
				maxLoad += SCargoAmount(SMicroCargoUnit(pContainerDef->capacityMicroSCU));
			}

			if (maxLoad.GetMicroCargoUnits() == 0)
			{
				continue;
			}

			CRY_ASSERT(maxLoad.GetMicroCargoUnits() % MICRO_TO_SCU == 0);
			SCargoAmount increment(SStandardCargoUnit(1));
			std::vector<SGridCapacityAndOccupancy> gridDataAndOccupancy = rVehicleData.gridDataAndOccupancy;
			CMTRand_int32 rndGen;
			rndGen.seed(static_cast<uint32>(i) + 1337u);

			RecordTimedVehiclePass(
				rVehicleData,
				unpackAndRepackTestResults,
				[&]() -> EPackingUnitTestResult
				{
					ECargoPackingResult packingResult = ECargoPackingResult::Success;
					SCargoAmount remainingSCU = maxLoad;
					SCargoAmount accumulatedLoad;
					uint64 entityIdCounter = 0;

					while (remainingSCU.GetMicroCargoUnits() > 0)
					{
						const double remSCUDouble = remainingSCU.GetFlooredStandardCargoUnits();
						const float randFloat = rndGen.GenerateFloat();
						const double scaled = std::pow(static_cast<double>(randFloat), 2.0) * remSCUDouble;
						const double clamped = std::ceil(scaled > 1.0 ? scaled : 1.0);
						increment = SCargoAmount(SStandardCargoUnit(SStandardCargoUnit(clamped).GetFlooredStandardCargoUnits()));
						if (remainingSCU < increment)
						{
							increment = remainingSCU;
						}

						CRY_ASSERT(increment.GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						CRY_ASSERT(increment > 0);
						CRY_ASSERT(remainingSCU >= increment);
						CRY_ASSERT(remainingSCU > 0);

						remainingSCU -= increment;
						CRY_ASSERT(remainingSCU .GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						accumulatedLoad += increment;
						CRY_ASSERT(accumulatedLoad .GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						CRY_ASSERT(accumulatedLoad <= maxLoad);

						addedResources[0].quantity = increment;
						packingPlan.containers.clear();
						packingPlan.initState = ContainerPacking::SPackingPlan::EInitializationState::Uninitialized;

						const ECargoPackingResult res = GeneratePackedResourceRequests(
							legalOwnerId,
							parenEntityId,
							rVehicleData.pVehicleClass,
							gridDataAndOccupancy,
							addedResources,
							eRPF_ForceResourceMapGeneration,
							packingPlan);
						if (res != ECargoPackingResult::Success)
						{
							packingResult = res;
						}
						else
						{
							AccumulateContainerMetrics(
								packingPlan,
								rVehicleData.pVehicleClass,
								largestNumFreeSpaces,
								largestNumFreeSpacesName,
								largestNumEntries,
								largestNumEntriesName,
								totalNumFreeSpaces,
								totalNumEntries,
								numFreeSpaces,
								numEntries,
								numOccupiedPasses);
						}

						TEntityResourceMaps entityResourcesMaps;
						SCargoAmount entityResourceMapsTotal;
						InitializePersistenceDataFromPackingResults(
							entityIdCounter,
							packingPlan.containers,
							gridDataAndOccupancy,
							entityResourcesMaps,
							entityResourceMapsTotal);

						CRY_ASSERT(remainingSCU == (maxLoad - accumulatedLoad));

						int64 foundLoad = 0;
						for (const SGridCapacityAndOccupancy& rG : gridDataAndOccupancy)
						{
							foundLoad += rG.occupancy_Raw.GetMicroCargoUnits();
						}
						CRY_ASSERT(foundLoad == accumulatedLoad.GetMicroCargoUnits());
						if (foundLoad != accumulatedLoad.GetMicroCargoUnits())
						{
							return ePTR_UnpackAndRepackTestFailed;
						}

						for (size_t unpackPass = 0; unpackPass < 3; ++unpackPass)
						{
							const SCargoAmount accumulatedLoadBeforeUnpacking = accumulatedLoad;
							CRY_ASSERT(!entityResourcesMaps.empty());
							CRY_ASSERT(entityResourceMapsTotal == accumulatedLoadBeforeUnpacking);

							SCargoAmount removedRequestedSCU(SStandardCargoUnit(1));
							if (accumulatedLoad.GetFlooredStandardCargoUnits() > 1.0)
							{
								const float unpackRand = rndGen.GenerateFloat();
								const double scaledUnpack = std::floor(static_cast<double>(unpackRand) * accumulatedLoad.GetFlooredStandardCargoUnits());
								removedRequestedSCU = SCargoAmount(SStandardCargoUnit(scaledUnpack > 1.0 ? scaledUnpack : 1.0));
							}

							accumulatedLoad -= removedRequestedSCU;
							std::vector<ICargoSystem::SSellingResourceQuantityEntry> removedResources;
							ICargoSystem::SSellingResourceQuantityEntry sellEntry;
							sellEntry.resourceClassGUID = testResourceGUID;
							sellEntry.legalOwnerId = legalOwnerId;
							sellEntry.quantity = removedRequestedSCU;
							removedResources.push_back(sellEntry);

							CRY_ASSERT(removedRequestedSCU.GetMicroCargoUnits() % MICRO_TO_SCU == 0);
							CRY_ASSERT(accumulatedLoad.GetMicroCargoUnits() % MICRO_TO_SCU == 0);
							CRY_ASSERT(removedResources[0].quantity.GetMicroCargoUnits() % MICRO_TO_SCU == 0);

							ContainerPacking::SUnpackingPlan unpackingPlan;
							const ECargoPackingResult unpackingResult = GenerateUnpackedResourceRequests(
								parenEntityId,
								rVehicleData.pVehicleClass,
								gridDataAndOccupancy,
								entityResourcesMaps,
								std::move(removedResources),
								unpackingPlan);
							if (unpackingResult != ECargoPackingResult::Success)
							{
								CRY_ASSERT(unpackingResult == ECargoPackingResult::Success);
								return ePTR_UnpackAndRepackTestFailed;
							}

							std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> pendingRepacks;
							pendingRepacks.reserve(64);
							std::vector<ContainerPacking::SItem, TempAllocator<ContainerPacking::SItem>> removedEntries;
							removedEntries.reserve(64);
							TEntityResourceMaps removedEntityResourcesMaps;
							TEntityResourceMaps splitEntityResourceMaps;
							SCargoAmount verifiedRemoved;

							for (const ContainerPacking::SUnpackingPlan::SUnpackedContainer& rUnpackedContainer : unpackingPlan.unpackedEntriesByContainer)
							{
								for (const ContainerPacking::SItem& rEntry : rUnpackedContainer.unpackedEntries)
								{
									TEntityResourceMaps::iterator it = entityResourcesMaps.find(rEntry.entityId);
									CRY_ASSERT(it != entityResourcesMaps.end());
									const TResourceValueMap entityResourceMap = it->second;
									entityResourcesMaps.erase(it);

									if (rEntry.creationRequest.quantity == SUnpackingPlan::kMarkedUnpacked)
									{
										const std::pair<TEntityResourceMaps::iterator, bool> res = removedEntityResourcesMaps.emplace(rEntry.entityId, entityResourceMap);
										CRY_ASSERT(res.second);
										removedEntries.push_back(rEntry);
										verifiedRemoved += QCUVolumeToCargoVolume(SQuantizedContainerUnit(rEntry.gridBox.GetVolume()));
									}
									else if (rEntry.creationRequest.quantity == SUnpackingPlan::kMarkedSplit)
									{
										const SCargoAmount scuVolume = QCUVolumeToCargoVolume(SQuantizedContainerUnit(rEntry.gridBox.GetVolume()));
										const SCargoAmount remainingSplit(SMicroCargoUnit(rEntry.resourceValueMap.begin()->second));
										CRY_ASSERT(scuVolume > remainingSplit);
										const SCargoAmount diffSCU = scuVolume - remainingSplit;
										verifiedRemoved += diffSCU;
										splitEntityResourceMaps.emplace(rEntry.entityId, rEntry.resourceValueMap);
										removedEntries.push_back(rEntry);
									}
									else if (rEntry.creationRequest.quantity == SUnpackingPlan::kMarkedRepacked)
									{
										pendingRepacks.push_back(rEntry);
									}
									else
									{
										CRY_ASSERT(false);
									}
								}
							}

							CRY_ASSERT(verifiedRemoved == removedRequestedSCU);
							if (verifiedRemoved != removedRequestedSCU)
							{
								return ePTR_UnpackAndRepackTestFailed;
							}

							std::vector<ICargoSystem::SResourceQuantityEntry> splitsResources;
							splitsResources.reserve(splitEntityResourceMaps.size());
							for (const std::pair<const EntityId, TResourceValueMap>& rSplitMap : splitEntityResourceMaps)
							{
								CRY_ASSERT(rSplitMap.second.size() == 1);
								const std::pair<SResourceWithQuality<CryGUID>, int64>& rResPair = *rSplitMap.second.begin();
								std::vector<ICargoSystem::SResourceQuantityEntry>::iterator foundIt = std::find_if(
									splitsResources.begin(),
									splitsResources.end(),
									[&rResPair](const ICargoSystem::SResourceQuantityEntry& rExisting)
									{
										return rExisting.resourceInstance == rResPair.first;
									});
								if (foundIt == splitsResources.end())
								{
									ICargoSystem::SResourceQuantityEntry splitEntry;
									splitEntry.resourceInstance = rResPair.first;
									splitEntry.quantity = SCargoAmount(SMicroCargoUnit(rResPair.second));
									splitsResources.push_back(splitEntry);
								}
								else
								{
									foundIt->quantity += SCargoAmount(SMicroCargoUnit(rResPair.second));
								}
							}

							std::vector<ContainerPacking::SContainer> remainingContainers = unpackingPlan.repackingPlan.containers;
							for (ContainerPacking::SContainer& rContainer : remainingContainers)
							{
								uint64 totalVolume = 0;
								uint64 prePackedVolume = 0;
								uint64 rePackedVolume = 0;
								SCargoAmount totalVolumeSCU;
								SCargoAmount prePackedVolumeSCU;
								SCargoAmount rePackedVolumeSCU;

								for (size_t itemIdx = 0; itemIdx < rContainer.numEntriesBeforePacking; ++itemIdx)
								{
									const uint64 prepackedVolumeQCU = rContainer.items[itemIdx].gridBox.GetVolume();
									CRY_ASSERT(rContainer.currentOccupancyVolumeQCU.qcu >= prepackedVolumeQCU);
									totalVolume += prepackedVolumeQCU;
									prePackedVolume += prepackedVolumeQCU;
									totalVolumeSCU += QCUVolumeToCargoVolume(SQuantizedContainerUnit(prepackedVolumeQCU));
									prePackedVolumeSCU += QCUVolumeToCargoVolume(SQuantizedContainerUnit(prepackedVolumeQCU));
								}

								for (size_t itemIdx = rContainer.numEntriesBeforePacking; itemIdx < rContainer.items.size(); ++itemIdx)
								{
									const uint64 repackedVolumeQCU = rContainer.items[itemIdx].gridBox.GetVolume();
									CRY_ASSERT(rContainer.currentOccupancyVolumeQCU.qcu >= repackedVolumeQCU);
									rContainer.currentOccupancyVolumeQCU.qcu -= repackedVolumeQCU;
									rePackedVolume += repackedVolumeQCU;
									totalVolume += repackedVolumeQCU;
									totalVolumeSCU += QCUVolumeToCargoVolume(SQuantizedContainerUnit(repackedVolumeQCU));
									rePackedVolumeSCU += QCUVolumeToCargoVolume(SQuantizedContainerUnit(repackedVolumeQCU));
								}

								if (rContainer.numEntriesBeforePacking < rContainer.items.size())
								{
									rContainer.items.erase(rContainer.items.begin() + rContainer.numEntriesBeforePacking, rContainer.items.end());
								}
								rContainer.numEntriesBeforePacking = 0;

								CRY_ASSERT(prePackedVolume + rePackedVolume == totalVolume);
								CRY_ASSERT(totalVolume - rePackedVolume == rContainer.currentOccupancyVolumeQCU.qcu);
								CRY_ASSERT(prePackedVolume == rContainer.currentOccupancyVolumeQCU.qcu);
								CRY_ASSERT(rContainer.capacityVolumeQCU.qcu >= rContainer.currentOccupancyVolumeQCU.qcu);

								const SCargoAmount cargoGridOccupancySCU = QCUVolumeToCargoVolume(rContainer.currentOccupancyVolumeQCU);
								CRY_ASSERT(prePackedVolumeSCU + rePackedVolumeSCU == totalVolumeSCU);
								CRY_ASSERT(totalVolumeSCU - rePackedVolumeSCU == cargoGridOccupancySCU);
								CRY_ASSERT(prePackedVolumeSCU == cargoGridOccupancySCU);
							}

							InitializePersistenceDataFromPackingResults(
								entityIdCounter,
								remainingContainers,
								gridDataAndOccupancy,
								entityResourcesMaps,
								entityResourceMapsTotal);

							if (!pendingRepacks.empty())
							{
								ContainerPacking::SPackingPlan repackPlan;
								InitializePackingPlanFromGridAndOccupancyVec(
									legalOwnerId,
									rVehicleData.pVehicleClass,
									gridDataAndOccupancy,
									repackPlan,
									ePIF_GenerateFreeSpaces);
								const ECargoPackingResult repackingResult = GenerateCargoPackingPlan(pendingRepacks, repackPlan);
								if (repackingResult != ECargoPackingResult::Success)
								{
									CRY_ASSERT(repackingResult == ECargoPackingResult::Success);
									return ePTR_UnpackAndRepackTestFailed;
								}
								InitializePersistenceDataFromPackingResults(
									entityIdCounter,
									repackPlan.containers,
									gridDataAndOccupancy,
									entityResourcesMaps,
									entityResourceMapsTotal);
							}

							if (!splitsResources.empty())
							{
								ContainerPacking::SPackingPlan addSplitsPlan;
								const ECargoPackingResult addSplitsResult = GeneratePackedResourceRequests(
									legalOwnerId,
									parenEntityId,
									rVehicleData.pVehicleClass,
									gridDataAndOccupancy,
									splitsResources,
									eRPF_ForceResourceMapGeneration,
									addSplitsPlan);
								if (addSplitsResult != ECargoPackingResult::Success)
								{
									CRY_ASSERT(addSplitsResult == ECargoPackingResult::Success);
									return ePTR_UnpackAndRepackTestFailed;
								}
								InitializePersistenceDataFromPackingResults(
									entityIdCounter,
									addSplitsPlan.containers,
									gridDataAndOccupancy,
									entityResourcesMaps,
									entityResourceMapsTotal);
							}

							CRY_ASSERT(removedResources.empty() && removedRequestedSCU > 0);
							std::vector<ICargoSystem::SResourceQuantityEntry> reAddResources;
							ICargoSystem::SResourceQuantityEntry reAddEntry;
							reAddEntry.resourceInstance.m_materialId = testResourceGUID;
							reAddEntry.resourceInstance.m_quality = Crafting::SMaterialQuality();
							reAddEntry.quantity = removedRequestedSCU;
							reAddResources.push_back(reAddEntry);

							ContainerPacking::SPackingPlan reAddPlan;
							const ECargoPackingResult reAddRemovedResources = GeneratePackedResourceRequests(
								legalOwnerId,
								parenEntityId,
								rVehicleData.pVehicleClass,
								gridDataAndOccupancy,
								reAddResources,
								eRPF_ForceResourceMapGeneration,
								reAddPlan);
							if (reAddRemovedResources != ECargoPackingResult::Success)
							{
								CRY_ASSERT(reAddRemovedResources == ECargoPackingResult::Success);
								return ePTR_UnpackAndRepackTestFailed;
							}

							SQuantizedContainerUnit totalQcu(0);
							for (const ContainerPacking::SContainer& rContainer : reAddPlan.containers)
							{
								uint64 accumulatedVolume = 0;
								for (const ContainerPacking::SItem& rItem : rContainer.items)
								{
									accumulatedVolume += rItem.gridBox.GetVolume();
								}
								CRY_ASSERT(accumulatedVolume == rContainer.currentOccupancyVolumeQCU.qcu);
								if (accumulatedVolume != rContainer.currentOccupancyVolumeQCU.qcu)
								{
									return ePTR_UnpackAndRepackTestFailed;
								}
								totalQcu.qcu += accumulatedVolume;
							}

							const SCargoAmount totalSCU = QCUVolumeToCargoVolume(totalQcu);
							CRY_ASSERT(totalSCU == accumulatedLoadBeforeUnpacking);
							accumulatedLoad = totalSCU;
							CRY_ASSERT(accumulatedLoadBeforeUnpacking == accumulatedLoad);
							if (accumulatedLoadBeforeUnpacking != accumulatedLoad)
							{
								return ePTR_UnpackAndRepackTestFailed;
							}

							InitializePersistenceDataFromPackingResults(
								entityIdCounter,
								reAddPlan.containers,
								gridDataAndOccupancy,
								entityResourcesMaps,
								entityResourceMapsTotal);
						}
					}

					if (packingResult != ECargoPackingResult::Success)
					{
						return ePTR_UnpackAndRepackTestFailed;
					}

					CRY_ASSERT(remainingSCU == 0);
					return ePTR_Success;
				});
		}

		const CryStringT<char> freeSpacesLog = FormatFreeSpacesMetadataLog(
			largestNumFreeSpaces,
			largestNumFreeSpacesName,
			largestNumEntries,
			largestNumEntriesName,
			totalNumFreeSpaces,
			totalNumEntries,
			numFreeSpaces,
			numEntries,
			numOccupiedPasses);
		LogTestResults(unpackAndRepackTestResults, freeSpacesLog, rTestLog);
		return unpackAndRepackTestResults.overallTestResult;
	}

	EPackingUnitTestResult RunOcclusionTest(
		const CryGUID& testResourceGUID,
		const std::vector<SVehicleTestData>& vehicleTestData,
		CryStringT<char>& rTestLog,
		CryStackStringT<char, 512>& rErrorText)
	{
		(void)rErrorText;
		SVehicleTestResults occlusionTestResults("Occlusion Tests");
		occlusionTestResults.subPassResults.reserve(vehicleTestData.size());

		uint64 largestNumFreeSpaces = 0;
		const char* largestNumFreeSpacesName = "(unknown)";
		uint64 largestNumEntries = 0;
		const char* largestNumEntriesName = "(unknown)";
		uint64 totalNumFreeSpaces = 0;
		uint64 totalNumEntries = 0;
		uint64 numOccupiedPasses = 0;
		std::vector<uint64> numFreeSpaces;
		std::vector<uint64> numEntries;

		std::vector<ICargoSystem::SResourceQuantityEntry> addedResources;
		ICargoSystem::SResourceQuantityEntry entry;
		entry.resourceInstance.m_materialId = testResourceGUID;
		entry.resourceInstance.m_quality = Crafting::SMaterialQuality();
		entry.quantity = SCargoAmount();
		addedResources.push_back(entry);

		ContainerPacking::SPackingPlan packingPlan;
		for (size_t i = 0; i < vehicleTestData.size(); ++i)
		{
			const SVehicleTestData& rVehicleData = vehicleTestData[i];
			const EntityId parentEntityId(1000ULL + i);
			const EntityId legalOwnerId(10000ULL + i);

			SCargoAmount maxLoad;
			addedResources[0].quantity = SCargoAmount();
			for (const SCargoGridTestData& rGridData : rVehicleData.cargoGridTestData)
			{
				const SInventoryContainerDef* pContainerDef = rGridData.containerParamsRecord.GetRootStruct();
				maxLoad += SCargoAmount(SMicroCargoUnit(pContainerDef->capacityMicroSCU));
			}

			if (maxLoad.GetMicroCargoUnits() == 0)
			{
				continue;
			}

			CRY_ASSERT(maxLoad.GetMicroCargoUnits() % MICRO_TO_SCU == 0);
			SCargoAmount increment(SStandardCargoUnit(1));
			std::vector<SGridCapacityAndOccupancy> gridDataAndOccupancy = rVehicleData.gridDataAndOccupancy;
			CMTRand_int32 rndGen;
			rndGen.seed(static_cast<uint32>(i) + 9999u);
			uint64 entityIdCounter = 0;

			RecordTimedVehiclePass(
				rVehicleData,
				occlusionTestResults,
				[&]() -> EPackingUnitTestResult
				{
					struct SOcclusionMap
					{
						SGridBox gridBox;
						uint16 treeId = 0;
					};

					SCargoAmount totalOcclusionSCU;
					IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();
					for (SGridCapacityAndOccupancy& rGridData : gridDataAndOccupancy)
					{
						const IEntityClass* pGridClass = pClassRegistry->FindClass(rGridData.cargoGridClass);
						CRY_ASSERT(pGridClass);
						const SInventoryContainerComponentParams* pContainerParams = pGridClass->GetComponentParams<SInventoryContainerComponentParams>(
							IInventoryContainerComponent::GetClassComponentId());
						CRY_ASSERT(pContainerParams);
						const SInventoryContainerDef* pContainerDef = pContainerParams->m_containerParams.GetRootStruct();
						CRY_ASSERT(pContainerDef);
						const SInventoryOpenContainerTypeDef* pOpenInvParams = pContainerDef->GetOpenInventoryParams();
						CRY_ASSERT(pOpenInvParams);

						const Vec3_tpl<uint64> containerDimensionsQCU = ContainerPacking::GridAlignDimensions(pOpenInvParams->interiorDimensions);
						CRY_ASSERT(!containerDimensionsQCU.IsAnyZero());

						const uint32 numOcclusions = rndGen.rand_int32() % 3u;
						const uint64 maxSCUX = containerDimensionsQCU.x / 125ULL;
						for (uint32 occIdx = 0; occIdx < numOcclusions; ++occIdx)
						{
							const uint64 minX = containerDimensionsQCU.x > 125ULL
								? 125ULL * ((((static_cast<uint64>(rndGen.rand_int32()) << 32) | static_cast<uint64>(rndGen.rand_int32())) % (containerDimensionsQCU.x - 125ULL)) / 125ULL)
								: 0ULL;
							const uint64 minY = containerDimensionsQCU.y > 125ULL
								? 125ULL * ((((static_cast<uint64>(rndGen.rand_int32()) << 32) | static_cast<uint64>(rndGen.rand_int32())) % (containerDimensionsQCU.y - 125ULL)) / 125ULL)
								: 0ULL;

							uint64 sizeXUnits = (((static_cast<uint64>(rndGen.rand_int32()) << 32) | static_cast<uint64>(rndGen.rand_int32())) % maxSCUX);
							uint64 sizeYUnits = (((static_cast<uint64>(rndGen.rand_int32()) << 32) | static_cast<uint64>(rndGen.rand_int32())) % maxSCUX);
							if (sizeXUnits == 0)
							{
								sizeXUnits = 1;
							}
							if (sizeXUnits > 4)
							{
								sizeXUnits = 4;
							}
							if (sizeYUnits == 0)
							{
								sizeYUnits = 1;
							}
							if (sizeYUnits > 4)
							{
								sizeYUnits = 4;
							}

							SGridBox occlusionSquare = SGridBox::FromMinAndSize(
								Vec3_tpl<uint64>(minX, minY, 0),
								Vec3_tpl<uint64>(sizeXUnits * 125ULL, sizeYUnits * 125ULL, containerDimensionsQCU.z));
							if (occlusionSquare.max.x >= containerDimensionsQCU.x)
							{
								occlusionSquare.max.x = containerDimensionsQCU.x - 1;
							}
							if (occlusionSquare.max.y >= containerDimensionsQCU.y)
							{
								occlusionSquare.max.y = containerDimensionsQCU.y - 1;
							}
							occlusionSquare.max.z = containerDimensionsQCU.z - 1;
							rGridData.occlusions.push_back(occlusionSquare);
						}

						std::vector<SGridBox>& rOcclusions = rGridData.occlusions;
						std::vector<SGridBox, TempAllocator<SGridBox>> mergedOcclusions;
						mergedOcclusions.reserve(rOcclusions.size());
						std::vector<SOcclusionMap, TempAllocator<SOcclusionMap>> mergedOcclusionMap;
						mergedOcclusionMap.reserve(rOcclusions.size());
						GridSquareTree<SOcclusionMap, uint16> occlusionTree;

						for (const SGridBox& rOcc : rOcclusions)
						{
							const SGridSquare occSquare(rOcc.min.x, rOcc.min.y, rOcc.max.x, rOcc.max.y);
							SOcclusionMap* pMergedOcclusion = nullptr;
							occlusionTree.ExecuteOnEntriesIntersecting(
								occSquare,
								[&pMergedOcclusion, &rOcc](SOcclusionMap& rExisting)
								{
									if (pMergedOcclusion == nullptr)
									{
										pMergedOcclusion = &rExisting;
										pMergedOcclusion->gridBox.Add(rOcc);
									}
								});

							if (pMergedOcclusion != nullptr)
							{
								const SGridSquare updatedSquare(
									pMergedOcclusion->gridBox.min.x,
									pMergedOcclusion->gridBox.min.y,
									pMergedOcclusion->gridBox.max.x,
									pMergedOcclusion->gridBox.max.y);
								occlusionTree.UpdateOrInsert(pMergedOcclusion->treeId, updatedSquare, pMergedOcclusion);
							}
							else
							{
								SOcclusionMap newMap;
								newMap.gridBox = rOcc;
								mergedOcclusionMap.push_back(newMap);
								SOcclusionMap& rBack = mergedOcclusionMap.back();
								rBack.treeId = occlusionTree.Insert(occSquare, &rBack);
							}
						}

						occlusionTree.ExecuteOnEntries(
							[&mergedOcclusions](SOcclusionMap& rOcc)
							{
								mergedOcclusions.push_back(rOcc.gridBox);
							});

						CRY_ASSERT(mergedOcclusions.size() <= mergedOcclusionMap.size());
						CRY_ASSERT(mergedOcclusionMap.size() <= rOcclusions.size());

						bool bMergedAny = true;
						while (bMergedAny)
						{
							bMergedAny = false;
							occlusionTree.Clear();
							mergedOcclusionMap.clear();
							for (const SGridBox& rOcc : mergedOcclusions)
							{
								const SGridSquare occSquare(rOcc.min.x, rOcc.min.y, rOcc.max.x, rOcc.max.y);
								SOcclusionMap* pMergedOcclusion = nullptr;
								occlusionTree.ExecuteOnEntriesIntersecting(
									occSquare,
									[&pMergedOcclusion, &rOcc](SOcclusionMap& rExisting)
									{
										if (pMergedOcclusion == nullptr)
										{
											pMergedOcclusion = &rExisting;
											pMergedOcclusion->gridBox.Add(rOcc);
										}
									});

								if (pMergedOcclusion != nullptr)
								{
									bMergedAny = true;
									const SGridSquare updatedSquare(
										pMergedOcclusion->gridBox.min.x,
										pMergedOcclusion->gridBox.min.y,
										pMergedOcclusion->gridBox.max.x,
										pMergedOcclusion->gridBox.max.y);
									occlusionTree.UpdateOrInsert(pMergedOcclusion->treeId, updatedSquare, pMergedOcclusion);
								}
								else
								{
									SOcclusionMap newMap;
									newMap.gridBox = rOcc;
									mergedOcclusionMap.push_back(newMap);
									SOcclusionMap& rBack = mergedOcclusionMap.back();
									rBack.treeId = occlusionTree.Insert(occSquare, &rBack);
								}
							}

							if (bMergedAny)
							{
								mergedOcclusions.clear();
								occlusionTree.ExecuteOnEntries(
									[&mergedOcclusions](SOcclusionMap& rOcc)
									{
										mergedOcclusions.push_back(rOcc.gridBox);
									});
							}
						}

						for (size_t occA = 0; occA < mergedOcclusions.size(); ++occA)
						{
							const SGridBox& rGridBoxA = mergedOcclusions[occA];
							for (size_t occB = 0; occB < mergedOcclusions.size(); ++occB)
							{
								if (occA == occB)
								{
									continue;
								}
								const SGridBox& rGridBoxB = mergedOcclusions[occB];
								CRY_ASSERT(rGridBoxA.GetIntersection(rGridBoxB).IsInvalid());
							}
						}

						rOcclusions.assign(mergedOcclusions.begin(), mergedOcclusions.end());
						CRY_ASSERT(mergedOcclusions.size() <= rOcclusions.size());

						uint64 gridOccludedQcu = 0;
						for (size_t occA = 0; occA < rOcclusions.size(); ++occA)
						{
							const SGridBox& rGridBoxA = rOcclusions[occA];
							for (size_t occB = 0; occB < rOcclusions.size(); ++occB)
							{
								if (occA == occB)
								{
									continue;
								}
								const SGridBox& rGridBoxB = rOcclusions[occB];
								CRY_ASSERT(rGridBoxA.GetIntersection(rGridBoxB).IsInvalid());
							}
							gridOccludedQcu += rGridBoxA.GetVolume();
						}
						totalOcclusionSCU += QCUVolumeToCargoVolume(SQuantizedContainerUnit(gridOccludedQcu));
					}

					const SCargoAmount maxAvailableLoad = maxLoad - totalOcclusionSCU;
					SCargoAmount remainingSCU = maxAvailableLoad;
					SCargoAmount accumulatedLoad;
					ECargoPackingResult packingResult = ECargoPackingResult::Success;

					while (remainingSCU.GetMicroCargoUnits() > 0)
					{
						const double remSCUDouble = remainingSCU.GetFlooredStandardCargoUnits();
						const float randFloat = rndGen.GenerateFloat();
						const double scaled = std::pow(static_cast<double>(randFloat), 2.0) * remSCUDouble;
						const double clamped = std::ceil(scaled > 1.0 ? scaled : 1.0);
						increment = SCargoAmount(SStandardCargoUnit(SStandardCargoUnit(clamped).GetFlooredStandardCargoUnits()));
						if (remainingSCU < increment)
						{
							increment = remainingSCU;
						}

						CRY_ASSERT(increment.GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						CRY_ASSERT(increment > 0);
						CRY_ASSERT(remainingSCU >= increment);
						CRY_ASSERT(remainingSCU > 0);

						remainingSCU -= increment;
						CRY_ASSERT(remainingSCU .GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						accumulatedLoad += increment;
						CRY_ASSERT(accumulatedLoad .GetMicroCargoUnits() % MICRO_TO_SCU == 0);
						CRY_ASSERT(accumulatedLoad <= maxAvailableLoad);
						addedResources[0].quantity = increment;
						packingPlan = ContainerPacking::SPackingPlan();

						const ECargoPackingResult res = GeneratePackedResourceRequests(
							legalOwnerId,
							parentEntityId,
							rVehicleData.pVehicleClass,
							gridDataAndOccupancy,
							addedResources,
							eRPF_None,
							packingPlan);
						if (res != ECargoPackingResult::Success)
						{
							packingResult = res;
						}
						else
						{
							AccumulateContainerMetrics(
								packingPlan,
								rVehicleData.pVehicleClass,
								largestNumFreeSpaces,
								largestNumFreeSpacesName,
								largestNumEntries,
								largestNumEntriesName,
								totalNumFreeSpaces,
								totalNumEntries,
								numFreeSpaces,
								numEntries,
								numOccupiedPasses);
						}

						TEntityResourceMaps entityResourcesMaps;
						SCargoAmount entityResourceMapsTotal;
						InitializePersistenceDataFromPackingResults(
							entityIdCounter,
							packingPlan.containers,
							gridDataAndOccupancy,
							entityResourcesMaps,
							entityResourceMapsTotal);
					}

					if (packingResult != ECargoPackingResult::Success)
					{
						return ePTR_OcclusionTestFailed;
					}

					CRY_ASSERT((totalOcclusionSCU == SCargoAmount() && accumulatedLoad == maxLoad) || accumulatedLoad < maxLoad);

					int64 foundLoad = 0;
					for (const SGridCapacityAndOccupancy& rG : gridDataAndOccupancy)
					{
						foundLoad += rG.occupancy_Raw.GetMicroCargoUnits();
					}
					CRY_ASSERT((totalOcclusionSCU == SCargoAmount() && foundLoad == maxLoad.GetMicroCargoUnits()) || foundLoad < maxLoad.GetMicroCargoUnits());
					if ((totalOcclusionSCU == SCargoAmount() && foundLoad == maxLoad.GetMicroCargoUnits()) || foundLoad < maxLoad.GetMicroCargoUnits())
					{
						return ePTR_Success;
					}
					return ePTR_OcclusionTestFailed;
				});
		}

		const CryStringT<char> metaDataLog = FormatFreeSpacesMetadataLog(
			largestNumFreeSpaces,
			largestNumFreeSpacesName,
			largestNumEntries,
			largestNumEntriesName,
			totalNumFreeSpaces,
			totalNumEntries,
			numFreeSpaces,
			numEntries,
			numOccupiedPasses);
		LogTestResults(occlusionTestResults, metaDataLog, rTestLog);
		return occlusionTestResults.overallTestResult;
	}

	EPackingUnitTestResult RunPackingUnitTests(CryStringT<char>& rLogText, CryStackStringT<char, 512>& rErrorText)
	{
		std::vector<std::pair<CryStringT<char>, CryGUID>> resourceList;
		ResourceContainerUtilities::GetResourceDatabaseList(resourceList);
		if (resourceList.empty())
		{
			rErrorText = "Resource Type Database list is empty!?";
			return ePTR_TestsInitializationFailed;
		}

		IEntityClassRegistry* pClassRegistry = gEnv->pEntitySystem->GetClassRegistry();
		std::vector<CryGUID> testResources;
		testResources.reserve(256);

		for (const std::pair<CryStringT<char>, CryGUID>& rResourceEntry : resourceList)
		{
			DataCoreRecordRef<SResourceType> resourceParams(rResourceEntry.second);
			const SResourceType* pResourceType = resourceParams.GetRootStruct();
			if (pResourceType == nullptr || pResourceType->defaultCargoContainers == nullptr)
			{
				continue;
			}

			const SResourceTypeDefaultCargoContainers* pContainers = pResourceType->defaultCargoContainers;
			if (pContainers->oneSCU.GetRootStruct() != nullptr
				&& pContainers->twoSCU.GetRootStruct() != nullptr
				&& pContainers->fourSCU.GetRootStruct() != nullptr
				&& pContainers->eightSCU.GetRootStruct() != nullptr
				&& pContainers->sixteenSCU.GetRootStruct() != nullptr
				&& pContainers->twentyFourSCU.GetRootStruct() != nullptr
				&& pContainers->thirtyTwoSCU.GetRootStruct() != nullptr)
			{
				const IEntityClass* pOneSCUClass = pClassRegistry->FindClass(pContainers->oneSCU.GetGUID());
				if (pOneSCUClass != nullptr && InventoryUtils::GetGridOccupantProperties(pOneSCUClass) != nullptr)
				{
					testResources.push_back(rResourceEntry.second);
				}
			}
		}

		if (testResources.empty())
		{
			rErrorText = "No valid test resources!?";
			return ePTR_TestsInitializationFailed;
		}

		const CryGUID testResourceGUID = testResources[0];
		const DataCoreRecordRef<SInventoryContainerManagerDef> managerDefRecord = gEnv->pSystem->GetIDataCore()->GetRecordByName<SInventoryContainerManagerDef>("InventoryContainerManager.StarCitizen");
		const SInventoryContainerManagerDef* pManagerDef = managerDefRecord.GetRootStruct();

		std::vector<const IEntityClass*> packableEntityClasses;
		packableEntityClasses.reserve(8192);

		std::vector<SVehicleTestData> vehicleTestData;
		vehicleTestData.reserve(256);

		std::vector<const IEntityClass*, TempAllocator<const IEntityClass*>> vehicleClasses;
		vehicleClasses.reserve(256);

		pClassRegistry->ForEachClass(
			[&vehicleClasses, pManagerDef, &packableEntityClasses](const IEntityClass* pEntityClass) -> bool
			{
				if (pEntityClass->HasComponent(IVehicle::GetClassComponentId()))
				{
					vehicleClasses.push_back(pEntityClass);
					return true;
				}

				if (pEntityClass->HasComponent(IEntityComponentATCSpawnable::GetClassComponentId()))
				{
					return true;
				}

				const SItemDefinition* pItemDef = gEnv->pGame->GetItemDefinitionByClass(pEntityClass);
				if (pItemDef == nullptr)
				{
					return true;
				}

				if (pManagerDef != nullptr)
				{
					for (const SInventoryExcludedItemType& rExcluded : pManagerDef->excludedItemTypes)
					{
						if (rExcluded.itemType == pItemDef->Type)
						{
							if (rExcluded.subTypes.empty())
							{
								return true;
							}
							for (const EItemSubType subType : rExcluded.subTypes)
							{
								if (subType == pItemDef->SubType)
								{
									return true;
								}
							}
						}
					}
				}

				const SAttachableComponentParams* pAttachParams = pEntityClass->GetComponentParams<SAttachableComponentParams>(
					IAttachableComponent::GetClassComponentId());
				if (pAttachParams == nullptr || pAttachParams->inventoryOccupancyParams == nullptr)
				{
					return true;
				}

				const Vec3_tpl<float> occupancyDims = pAttachParams->AttachDef.GetInventoryOccupancyDimensionsFromLocalBounds();
				if (occupancyDims.x == 0.0f && occupancyDims.y == 0.0f && occupancyDims.z == 0.0f)
				{
					return true;
				}

				const SEntityPhysicsControllerParams* pPhysParams = pEntityClass->GetComponentParams<SEntityPhysicsControllerParams>(
					IEntityPhysicsController::GetClassComponentId());
				if (pPhysParams == nullptr || pPhysParams->pRigidBodyParams == nullptr || pPhysParams->pRigidBodyParams->mass <= 0.0f)
				{
					return true;
				}

				const SCargoAmount gridAlignedOccupancy = InventoryUtils::GetGridAlignedOccupancy(pEntityClass);
				if (gridAlignedOccupancy == SCargoAmount())
				{
					return true;
				}

				packableEntityClasses.push_back(pEntityClass);
				return true;
			});

		if (vehicleClasses.empty())
		{
			rErrorText = "No vehicle classes found!?";
			return ePTR_TestsInitializationFailed;
		}

		if (packableEntityClasses.empty())
		{
			rErrorText = "No packable entity classes found!?";
			return ePTR_TestsInitializationFailed;
		}

		SItemPortLoadoutParams defaultLoadout;
		for (const IEntityClass* pVehicleClass : vehicleClasses)
		{
			const SEntityComponentDefaultLoadoutParams* pLoadoutCompParams = pVehicleClass->GetComponentParams<SEntityComponentDefaultLoadoutParams>(
				IEntityComponentDefaultLoadout::GetClassComponentId());
			if (pLoadoutCompParams == nullptr || pLoadoutCompParams->loadout == nullptr)
			{
				continue;
			}

			std::vector<EItemType, TempAllocator<EItemType>> emptyWhitelist;
			pLoadoutCompParams->loadout->GeneratePortLoadoutParams(defaultLoadout, nullptr, false, 0, false, emptyWhitelist);

			SVehicleTestData testData;
			testData.pVehicleClass = pVehicleClass;
			testData.cargoGridTestData.reserve(8);
			CollectCargoGridData_Recursive(defaultLoadout.items, testData);
			if (!testData.cargoGridTestData.empty())
			{
				vehicleTestData.push_back(std::move(testData));
			}
		}

		if (vehicleTestData.empty())
		{
			rErrorText = "No vehicle loadouts found!?";
			return ePTR_TestsInitializationFailed;
		}

		uint64 numPassed = 0;
		uint64 numFailed = 0;
		uint64 combinedResult = ePTR_Success;
		CryStringT<char> testLog;

		const EPackingUnitTestResult nonSCUResult = RunNonSCULoadPackingTest(packableEntityClasses, vehicleTestData, testLog, rErrorText);
		combinedResult |= nonSCUResult;
		if (nonSCUResult != ePTR_Success)
		{
			++numFailed;
			if (!rErrorText.empty())
			{
				rErrorText += " | ";
			}
			rErrorText += "Non-SCU Load Test Failed";
		}
		else
		{
			++numPassed;
		}

		const EPackingUnitTestResult accResult = RunAccumulatedLoadPackingTest(testResourceGUID, vehicleTestData, testLog, rErrorText);
		combinedResult |= accResult;
		if (accResult != ePTR_Success)
		{
			++numFailed;
			if (!rErrorText.empty())
			{
				rErrorText += " | ";
			}
			rErrorText += "Accumulated Load Test Failed";
		}
		else
		{
			++numPassed;
		}

		const EPackingUnitTestResult occResult = RunOcclusionTest(testResourceGUID, vehicleTestData, testLog, rErrorText);
		combinedResult |= occResult;
		if (occResult != ePTR_Success)
		{
			++numFailed;
			if (!rErrorText.empty())
			{
				rErrorText += " | ";
			}
			rErrorText += "Occlusion Test Failed";
		}
		else
		{
			++numPassed;
		}

		const EPackingUnitTestResult fullResult = RunVehicleFullLoadPackingTest(testResourceGUID, vehicleTestData, testLog, rErrorText);
		combinedResult |= fullResult;
		if (fullResult != ePTR_Success)
		{
			++numFailed;
			if (!rErrorText.empty())
			{
				rErrorText += " | ";
			}
			rErrorText += "Vehicle Full Load Test Failed";
		}
		else
		{
			++numPassed;
		}

		const EPackingUnitTestResult mixedResult = RunMixedResourcesPackingTest(testResources, vehicleTestData, testLog, rErrorText);
		combinedResult |= mixedResult;
		if (mixedResult != ePTR_Success)
		{
			++numFailed;
			if (!rErrorText.empty())
			{
				rErrorText += " | ";
			}
			rErrorText += "Mixed Resources Test Failed";
		}
		else
		{
			++numPassed;
		}

		const EPackingUnitTestResult partialResult = RunVehicleAllPartialLoadsPackingTest(testResourceGUID, vehicleTestData, testLog, rErrorText);
		combinedResult |= partialResult;
		if (partialResult != ePTR_Success)
		{
			++numFailed;
			if (!rErrorText.empty())
			{
				rErrorText += " | ";
			}
			rErrorText += "Vehicle All Partial Loads Test Failed";
		}
		else
		{
			++numPassed;
		}

		const EPackingUnitTestResult unpackResult = RunUnPackAndRepackPackingTest(testResourceGUID, vehicleTestData, testLog, rErrorText);
		combinedResult |= unpackResult;
		if (unpackResult != ePTR_Success)
		{
			++numFailed;
			if (!rErrorText.empty())
			{
				rErrorText += " | ";
			}
			rErrorText += "Unpack and Repack Test Failed";
		}
		else
		{
			++numPassed;
		}

		rLogText.Format(
			" \n"
			"/////////////////////////////////////////////////////////////////////////////////\n"
			"// Finished Cargo Packing Validation Tests\n"
			"// Results: %zu / %zu Passed\n"
			"/////////////////////////////////////////////////////////////////////////////////\n"
			"\n"
			"%s\n"
			"/////////////////////////////////////////////////////////////////////////////////\n",
			numPassed,
			numPassed + numFailed,
			testLog.c_str());

		return static_cast<EPackingUnitTestResult>(combinedResult);
	}

	void SPackingUnitTestDriver::Update()
	{
		CryAutoLock<CIGCriticalSection> lock(m_criticalSection);
		switch (m_testState)
		{
		case eUTS_WaitingForRequest:
		{
			m_testState = eUTS_TestsPending;
			break;
		}
		case eUTS_TestsPending:
		{
			m_testState = eUTS_ReadyToSubmitTestsJob;
			break;
		}
		case eUTS_ReadyToSubmitTestsJob:
		{
			m_testState = eUTS_TestsJobSubmitted;
			SBackgroundJob runPackingUnitTests;
			runPackingUnitTests.sJobName = "Cargo Packing Unit Tests";
			runPackingUnitTests.eSubSystem = PROFILE_GAME_CARGO;
			runPackingUnitTests.ePriority = 1;
			runPackingUnitTests.bRunAsBackgroundJob = true;
			runPackingUnitTests.pWaitState = nullptr;
			runPackingUnitTests.pFunctor = [this]()
			{
				{
					CryAutoLock<CIGCriticalSection> startLock(m_criticalSection);
					CRY_ASSERT(m_testState == eUTS_TestsJobSubmitted);
					m_testState = eUTS_TestsRunning;
				}

				CryStringT<char> logText;
				CryStackStringT<char, 512> errorText;
				const EPackingUnitTestResult result = RunPackingUnitTests(logText, errorText);

				{
					CryAutoLock<CIGCriticalSection> endLock(m_criticalSection);
					CRY_ASSERT(m_testState == eUTS_TestsRunning);
					std::swap(m_logText, logText);
					m_errorText = errorText;
					m_result = result;
					m_testState = eUTS_TestsComplete;
				}
			};

			gEnv->pLog->Log(
				" \n"
				"/////////////////////////////////////////////////////////////////////////////////\n"
				"// Running Cargo Packing Validation Tests...\n"
				"/////////////////////////////////////////////////////////////////////////////////\n");
			gEnv->pJobManager->SubmitBackgroundWork(runPackingUnitTests);
			break;
		}
		case eUTS_TestsComplete:
		{
			if (m_result != ePTR_Success)
			{
				CIG_TRACE_ERROR(PROFILE_GAME_CARGO, "Cargo Packing Unit Tests Failed: [$$]", m_errorText.c_str());
				gEnv->pLog->LogError("%s", m_errorText.c_str());
				gEnv->pLog->LogError("%s", m_logText.c_str());
			}
			else
			{
				gEnv->pLog->Log("%s", m_logText.c_str());
			}
			m_testState = eUTS_ResultsLogged;
			break;
		}
		default:
			break;
		}
	}
}

ECargoPackingResult CContainerPacking::InitializePackingPlan(
	const EntityId parentEntityId,
	const IEntityClass* pParentClass,
	const EntityId containerEntityId,
	const IEntityClass* pContainerClass,
	const SInventoryOpenContainerTypeDef* pOpenContainerParams,
	const SCargoAmount occupancy,
	const std::vector<SInventoryContainerGridItem>& rGridItems,
	ContainerPacking::SPackingPlan& rPackingPlan) const
{
	return CargoPacking::InitializePackingPlan(
		parentEntityId,
		pParentClass,
		containerEntityId,
		pContainerClass,
		pOpenContainerParams,
		occupancy,
		rGridItems,
		rPackingPlan);
}

ECargoPackingResult CContainerPacking::GenerateCargoUnpackingPlan(ContainerPacking::SUnpackingPlan& rUnpackingPlan) const
{
	return CargoPacking::GenerateCargoUnpackingPlan(rUnpackingPlan);
}

ECargoPackingResult CContainerPacking::InitializeUnpackingPlan(
	const ContainerPacking::SPackingPlan& rPackingPlan,
	ContainerPacking::SUnpackingPlan& rUnpackingPlan) const
{
	rUnpackingPlan.repackingPlan.containers = rPackingPlan.containers;
	rUnpackingPlan.repackingPlan.initState = rPackingPlan.initState;
	CargoPacking::SortUnpackingPlanContainersItems(rUnpackingPlan);
	return ECargoPackingResult::Success;
}

ECargoPackingResult CContainerPacking::AddItemToPackingPlan(
	const SInventoryContainerGridItem& rGridItem,
	const IEntityPtr pContainerEntity,
	ContainerPacking::SPackingPlan& rPackingPlan) const
{
	return CargoPacking::AddItemToPackingPlan(rGridItem, pContainerEntity, rPackingPlan);
}

ECargoPackingResult CContainerPacking::RemoveItemFromPackingFromPlan(
	const EntityId itemGEID,
	const IEntityPtr pContainerEntity,
	ContainerPacking::SPackingPlan& rPackingPlan) const
{
	return CargoPacking::RemoveItemFromPackingFromPlan(itemGEID, pContainerEntity, rPackingPlan);
}
