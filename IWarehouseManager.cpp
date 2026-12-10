#include "pch.h"
#include <ICIGCargoSystem/IWarehouseManager.h>

#include <CryCore/Assert/CryAssert.h>
#include <CryCore/Tracing/CigTrace.h>
#include <ICIGCargoSystem/ICargoSystem.h>

SWarehouseOrderStatus::SWarehouseOrderStatus(std::vector<SWarehouseOrder>& _orders)
	: currentProgressPercent(0.0f)
	, currentPackBatchNumEntities(0)
	, currentPackingProcessedCount(0)
	, currentTotalPackingCount(0)
	, initialCurrentPackingCount(0)
	, asyncProcessCount(0)
	, currentProcessTimer(ETIMER_GAME)
	, currentOrderIdx(0)
{
	orders = _orders;
	if (!orders.empty())
	{
		TryUpdateCurrentOrderIdx();
		const EntityId playerId = orders.front().playerId;
		const uint32 locationId = orders.front().locationId;
		const EntityId firstVehicleId = orders.front().vehicleId;

		for (const SWarehouseOrder& order : orders)
		{
			if (playerId != order.playerId || locationId != order.locationId || firstVehicleId != order.vehicleId)
			{
				CigTraceError(
					"SWarehouseOrderStatus::SWarehouseOrderStatus",
					"Orders in status do not all match playerIds[$$][$$] locationIds[$$][$$] vehicleIds[$$][$$]",
					cigTraceFld_EntityId(playerId),
					cigTraceFld_EntityId(order.playerId),
					cigTraceFld_LocationId(locationId),
					cigTraceFld_LocationId(order.locationId),
					cigTraceFld_EntityId(firstVehicleId),
					cigTraceFld_EntityId(order.vehicleId));
			}
		}
	}
}

EWarehouseStatusProgress SWarehouseOrderStatus::GetStatusProgress() const
{
	CRY_ASSERT(!orders.empty());
	for (std::vector<SWarehouseOrder>::const_iterator it = orders.begin(); it != orders.end(); ++it)
	{
		if (it->orderProgress != EWarehouseOrderProgress::kFinished)
		{
			return EWarehouseStatusProgress::kProcessing;
		}
	}
	return EWarehouseStatusProgress::kFinished;
}

SWarehouseOrder& SWarehouseOrderStatus::CurrentOrder()
{
	CRY_ASSERT(!orders.empty());
	CRY_ASSERT(currentOrderIdx < orders.size());
	return orders[currentOrderIdx];
}

const SWarehouseOrder& SWarehouseOrderStatus::CurrentOrder() const
{
	CRY_ASSERT(!orders.empty());
	CRY_ASSERT(currentOrderIdx < orders.size());
	return orders[currentOrderIdx];
}

bool SWarehouseOrderStatus::IsAutoOrderStatus() const
{
	CRY_ASSERT(!orders.empty());
	return orders[0].IsAutoOrder();
}

EntityId SWarehouseOrderStatus::GetPlayerId() const
{
	CRY_ASSERT(!orders.empty());
	return orders.front().playerId;
}

uint32 SWarehouseOrderStatus::GetLocationId() const
{
	CRY_ASSERT(!orders.empty());
	return orders.front().locationId;
}

EntityId SWarehouseOrderStatus::GetVehicleId() const
{
	CRY_ASSERT(!orders.empty());
	return vehicleId;
}

double SWarehouseOrderStatus::GetPriceByOrderType(EWarehouseOrderType type) const
{
	CRY_ASSERT(!orders.empty());
	double total = 0.0;
	for (const SWarehouseOrder& order : orders)
	{
		if (order.type == type)
		{
			total += order.price;
		}
	}
	return total;
}

float SWarehouseOrderStatus::GetLoadRateByOrder(const SWarehouseOrder& order) const
{
	CRY_ASSERT(!orders.empty());
	for (const SWarehouseOrder& o : orders)
	{
		if (o.debugRatePerSCU > 0.0f)
		{
			return o.debugRatePerSCU;
		}
	}

	if (order.type == EWarehouseOrderType::Sell
		|| order.type == EWarehouseOrderType::Repack
		|| order.type == EWarehouseOrderType::Deliver
		|| order.type == EWarehouseOrderType::Buy
		|| order.type == EWarehouseOrderType::Pickup)
	{
		return gEnv->pCargoSystem->GetWarehouseManager().GetLoadingAreaPerSCULoadRateInSeconds();
	}
	else if (order.type == EWarehouseOrderType::AutomatedBuy
		|| order.type == EWarehouseOrderType::AutomatedSell)
	{
		return static_cast<float>(order.durationTimeValue);
	}
	else
	{
		CigTraceError(
			"SWarehouseOrderStatus::GetLoadRateByOrder",
			"Invalid order type [$$]",
			"none");
		return 1.0f;
	}
}

bool SWarehouseOrderStatus::TryUpdateCurrentOrderIdx()
{
	CRY_ASSERT(!orders.empty());
	if (!orders.empty())
	{
		currentOrderIdx = static_cast<uint32>(orders.size() - 1);
		for (int32 i = 0; i < static_cast<int32>(orders.size()); ++i)
		{
			if (orders[i].orderProgress != EWarehouseOrderProgress::kFinished)
			{
				currentOrderIdx = static_cast<uint32>(i);
				return true;
			}
		}
	}
	return false;
}

void SWarehouseOrderStatus::InsertCurrentRepackOrder(SWarehouseOrder&& order)
{
	orders.insert(orders.begin() + currentOrderIdx + 1, std::move(order));
}

void SWarehouseOrderStatus::Debug_RemoveOrder(const SWarehouseOrder& order)
{
	for (std::vector<SWarehouseOrder>::iterator orderIt = orders.begin(); orderIt != orders.end(); ++orderIt)
	{
		if (orderIt->IsSameOrder(order))
		{
			orders.erase(orderIt);
			if (!orders.empty())
			{
				TryUpdateCurrentOrderIdx();
			}
			return;
		}
	}
}

SWarehouseStatusQuery::SWarehouseStatusQuery(const SWarehouseOrderStatus& status)
	: playerId(status.GetPlayerId())
	, locationId(status.GetLocationId())
	, vehicleId(status.GetVehicleId())
{
}
