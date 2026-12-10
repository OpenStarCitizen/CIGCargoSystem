#include "pch.h"
#include <ICIGCargoSystem/IEntityComponentResourceContainer.h>

#include <CigServices/Future.h>
#include <CigServices/ICigServices.h>
#include <CigServices/IInventoryApi.h>
#include <CryCore/Assert/CryAssert.h>
#include <CryCore/Tracing/CigTrace.h>
#include <CryEntitySystem/IEntityClass.h>
#include <CryEntitySystem/IEntitySnapshot.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <EASTL/vector.h>
#include <EntityGraph/EntityGraphQueryUtil.h>
#include <ICIGCargoSystem/ICargoSystem.h>
#include <utility>

IEntityComponentResourceContainer::SGlobalState::SGlobalState()
	: currentOperationId(0)
{
}

uint64 IEntityComponentResourceContainer::IncrementRequestId()
{
	IEntityComponentResourceContainer::SGlobalState* pGlobalState = gEnv->pCargoSystem->GetResourceContainerGlobalState();
	return ++pGlobalState->currentOperationId;
}

static EResourceContainerResult ValidateFreeFormModifyRequest(
	const SResourceValueState& currentMap,
	const TResourceValueMap& valueMap,
	EResourceContainerAction action,
	const SResourceContainerParams& params)
{
	if (params.GetMutabilityLevel() < EResourceContainerMutabilityLevel::ReadWrite)
	{
		return EResourceContainerResult::Error_TriedToModifyImmutableContainer;
	}

	if (!ResourceContainerUtilities::AreResourcesAllowed(params, valueMap))
	{
		return EResourceContainerResult::Error_ResourcesNotAllowed;
	}

	TResourceValueTmpMap tmpMap = ResourceContainerUtilities::MapAfterRequest(currentMap.ReadMap(), valueMap, action);
	const int64 checkCapacity = params.capacity->ConvertToMicroSCUs();
	const int64 requestOccupancy = ResourceContainerUtilities::GetValueMapOccupancy(tmpMap);

	if (checkCapacity < requestOccupancy)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"[Error_CapacityOverflow] checkCapacity[$$] < requestOccupancy[$$] : typeName[$$] action[$$]",
				cig_trace::details::SField_long<cigTraceFldDef_Long>(checkCapacity),
				cig_trace::details::SField_long<cigTraceFldDef_Long>(requestOccupancy),
				cigTraceFld_text<cigTraceFldDef_Text>(params.GetTypeName()),
				cig_trace::details::SField_int<cigTraceFldDef_Int>(static_cast<int32>(action)));
		}
		return EResourceContainerResult::Error_CapacityOverflow;
	}

	if (!ResourceContainerUtilities::AllValuesPositive(tmpMap))
	{
		return EResourceContainerResult::Error_OccupancyNegative;
	}

	return EResourceContainerResult::Success;
}

uint64 IEntityComponentResourceContainer::AsyncModifySerializedResourceMap(SCEvt_ResourceContainerModifySerializedValueMapRequest&& request)
{
	const uint64 requestId = IncrementRequestId();
	request.requestId = requestId;
	gEnv->pEntitySystem->QueueEventToComponent(this, request);
	return requestId;
}

uint64 IEntityComponentResourceContainer::AsyncModifySnapshotValues(
	SResourceContainerModifyMapValuesRequest&& request,
	CigMoveOnlyFunction<void(SCEvt_ResourceContainerModifyFreeFormValueResponse&&)>&& callback)
{
	SCEvt_ResourceContainerModifyFreeFormValueResponse failedResponse;
	failedResponse.m_pCallstack = nullptr;
	failedResponse.requestId = kInvalidResourceContainerRequestId;
	failedResponse.eResultCode = EResourceContainerResult::Error_InvalidRequest;

	TComponentPtr<IComponent> pc = request.pRequestingComponent;
	if (pc == nullptr || request.action == EResourceContainerAction::UNDEFINED)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"Invalid request [context:$$]",
				cigTraceFld_text<cigTraceFldDef_Name>(request.context.c_str()));
		}
		callback(std::move(failedResponse));
		return kInvalidResourceContainerRequestId;
	}

	if (request.values.empty())
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR(
				{ ETraceTag::Resource },
				"Invalid request, request empty [context:$$]",
				cigTraceFld_text<cigTraceFldDef_Name>(request.context.c_str()));
		}
		callback(std::move(failedResponse));
		return kInvalidResourceContainerRequestId;
	}

	cigFld::ContentList contentlist(10);
	for (const std::pair<const SInventoryId, std::map<EntityId, TResourceValueMap>>& inventoryEntry : request.values)
	{
		const SInventoryId& inventory = inventoryEntry.first;
		const std::map<EntityId, TResourceValueMap>& entries = inventoryEntry.second;
		contentlist.Add("[Inventory:$$]\n", inventory.GetHolderId());

		for (const std::pair<const EntityId, TResourceValueMap>& entityEntry : entries)
		{
			const EntityId& entity = entityEntry.first;
			const TResourceValueMap& map = entityEntry.second;
			contentlist.Add("\t[entity:$$]\n", entity);

			for (const std::pair<SResourceWithQuality<CryGUID>, int64>& valueEntry : map)
			{
				const SResourceWithQuality<CryGUID>& resourceInstance = valueEntry.first;
				const int64& amount = valueEntry.second;
				const int16 rawQuality = resourceInstance.GetQuality().GetRaw();
				contentlist.Add("  [value:<$$ Q$$, $$>]\n", resourceInstance.GetResource(), rawQuality, amount);
			}
		}
	}

	if (g_resourceContainerDebug.verbosity >= 2)
	{
		CIG_TRACE_INFO(
			{ ETraceTag::Resource },
			"[req component:$$] [action:$$] [context::$$]\n",
			cigTraceFld_text<cigTraceFldDef_Name>(pc->GetEntityPtr()->GetName()),
			cigTraceFld_text<cigTraceFldDef_Name>(SResourceContainerAction::FromEnum(request.action)),
			cigTraceFld_text<cigTraceFldDef_Name>(request.context.c_str()),
			contentlist);
	}

	ICIGServicesExternal* pServices = gEnv->pCIGServices->GetExternal();
	IInventoryApi* pInventoryAPI = (pServices != nullptr) ? pServices->GetInventoryApi() : nullptr;
	if (pServices == nullptr || pInventoryAPI == nullptr)
	{
		return static_cast<uint64>(-1);
	}

	eastl::vector<CFuture<EResourceContainerResult>> resFutures;
	const uint64 requestId = IncrementRequestId();

	for (const std::pair<const SInventoryId, std::map<EntityId, TResourceValueMap>>& inventoryEntry : request.values)
	{
		const SInventoryId& inventoryId = inventoryEntry.first;
		const std::map<EntityId, TResourceValueMap>& entries = inventoryEntry.second;

		std::vector<EntityId, TempAllocator<EntityId>> tmp_entities;
		for (const std::pair<const EntityId, TResourceValueMap>& entityEntry : entries)
		{
			tmp_entities.push_back(entityEntry.first);
		}

		std::pair<CPromise<EResourceContainerResult>, CFuture<EResourceContainerResult>> promisePair = future::MakePromise<EResourceContainerResult>();
		CPromise<EResourceContainerResult>& resPromise = promisePair.first;
		CFuture<EResourceContainerResult>& resFuture = promisePair.second;
		resFutures.push_back(resFuture);

		EntityGraph::SEntityGraphQueryFilterParams filterParams;
		filterParams.SetIncludeSnapshot(true);

		pInventoryAPI->AsyncQueryEntities(inventoryId, tmp_entities, filterParams, PROFILE_GAME_CARGO)
			.OnResolved([promise = std::move(resPromise), request, inventoryId](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result) mutable
			{
				if (result)
				{
					const EntityGraph::SEntityGraphQueryResult& response = result.GetSuccess();
					if (response.entities.empty())
					{
						if (g_resourceContainerDebug.verbosity >= 1)
						{
							CIG_TRACE_ERROR(
								{ ETraceTag::Resource },
								"Failed to find all entities, context[$$]",
								cigTraceFld_text<cigTraceFldDef_Name>(request.context.c_str()));
						}
						promise.Resolve(EResourceContainerResult::Error_ServiceFailure);
						return;
					}

					std::vector<EntityGraph::SSnapshotVariableSetRequest, TempAllocator<EntityGraph::SSnapshotVariableSetRequest>> changes;
					for (const EntityGraph::SEntityNode& node : response.entities)
					{
						IEntityClass* pClass = node.entityData.GetClass();
						if (pClass == nullptr)
						{
							promise.Resolve(EResourceContainerResult::Error_InvalidRequest);
							return;
						}

						const SResourceContainerParams* pResourceContainerParams = pClass->GetComponentParams<SResourceContainerParams>(GetClassComponentId());
						if (pResourceContainerParams == nullptr)
						{
							promise.Resolve(EResourceContainerResult::Error_InvalidRequest);
							return;
						}

						const TResourceValueMap& entry = request.values[inventoryId][node.entityData.GetEntityId()];

						SResourceCrcState crcMap;
						node.snapshot->Get(RC_SERIALIZED_MAP_NAME, crcMap);

						SResourceValueState resVal = ResourceContainerUtilities::ValueStateFromCrcState(crcMap);
						SResourceContainerInitArgs resourceContainerInitArgs(pResourceContainerParams, INVALID_ENTITYID, eastl::span<const uint32>(), false);
						resVal.AdjustValueMap(resourceContainerInitArgs);

						const EResourceContainerResult validationResult = ValidateFreeFormModifyRequest(resVal, entry, request.action, *pResourceContainerParams);
						if (validationResult != EResourceContainerResult::Success)
						{
							promise.Resolve(validationResult);
							return;
						}

						ResourceContainerUtilities::ModifyValueStateByAction(resVal, entry, request.action);

						std::shared_ptr<IEntitySnapshot> pSnapshot = gEnv->pEntitySystem->CreateSnapshot();
						pSnapshot->Set(RC_SERIALIZED_MAP_NAME, ResourceContainerUtilities::CrcStateFromResourceState(resVal));

						EntityGraph::SSnapshotVariableSetRequest snapshotRequest;
						snapshotRequest.entityId = node.entityData.GetEntityId();
						snapshotRequest.pSnapshot = pSnapshot;
						changes.push_back(snapshotRequest);
					}

					IInventoryApi* pCallbackInventoryApi = gEnv->pCIGServices->GetExternal()->GetInventoryApi();
					pCallbackInventoryApi->AsyncSetSnapshotVariables(inventoryId, changes, PROFILE_GAME_CARGO, EntityGraph::EPurpose::Unspecified)
						.OnResolved([promise = std::move(promise), request = std::move(request)](CigOptionalErrorResult<CigError>&& setResult) mutable
						{
							if (setResult)
							{
								promise.Resolve(EResourceContainerResult::Success);
							}
							else
							{
								if (g_resourceContainerDebug.verbosity >= 1)
								{
									CIG_TRACE_ERROR(
										{ ETraceTag::Resource },
										"Failed to set the resoure container snapshots, context[$$]. Error: $$",
										cigTraceFld_text<cigTraceFldDef_Name>(request.context.c_str()),
										setResult.GetError());
								}
								promise.Resolve(EResourceContainerResult::Error_ServiceFailure);
							}
						})
						.Detach();
				}
				else
				{
					if (g_resourceContainerDebug.verbosity >= 1)
					{
						CIG_TRACE_ERROR(
							{ ETraceTag::Resource },
							"Failed to obtain resource container classes, context[$$]. Error: $$",
							cigTraceFld_text<cigTraceFldDef_Name>(request.context.c_str()),
							result.GetError());
					}
					promise.Resolve(EResourceContainerResult::Error_ServiceFailure);
				}
			})
			.Detach();
	}

	future::JoinMultiple(std::move(resFutures))
		.Map([callback = std::move(callback), requestId](eastl::vector<EResourceContainerResult>&& results) mutable
		{
			SCEvt_ResourceContainerModifyFreeFormValueResponse response;
			response.requestId = requestId;
			response.eResultCode = EResourceContainerResult::Success;

			for (const EResourceContainerResult& res : results)
			{
				if (res != EResourceContainerResult::Success)
				{
					response.eResultCode = res;
					break;
				}
			}

			callback(std::move(response));
		})
		.Detach();

	return requestId;
}

uint64 IEntityComponentResourceContainer::AsyncModifyValueMaps(
	SResourceContainerModifyMapValuesRequest&& request,
	CigMoveOnlyFunction<void(SCEvt_ResourceContainerModifyFreeFormValueResponse&&)>&& callback)
{
	EResourceContainerResult resultCode = EResourceContainerResult::Success;

	std::map<SInventoryId, std::map<EntityId, TResourceValueMap>>::iterator it = request.values.begin();
	while (it != request.values.end())
	{
		IEntityPtr pInventory = gEnv->pEntitySystem->GetEntityPtr(it->first.GetHolderId());
		if (pInventory)
		{
			std::map<EntityId, TResourceValueMap>::iterator entityIt = it->second.begin();
			while (entityIt != it->second.end())
			{
				TComponentPtr<IEntityComponentResourceContainer> pResource = IComponent::QueryComponent<IEntityComponentResourceContainer>(entityIt->first);
				if (pResource)
				{
					SCEvt_ResourceContainerModifySerializedValueMapRequest unstowedRequest;
					unstowedRequest.action = request.action;
					unstowedRequest.pRegisteredComponent = request.pRequestingComponent;
					unstowedRequest.valueMap = entityIt->second;

					pResource->ModifySerializedValues(
						std::move(unstowedRequest),
						[&resultCode](SCEvt_ResourceContainerModifySerializedValueMapResponse&& response)
						{
							if (response.eResultCode != EResourceContainerResult::Success)
							{
								resultCode = response.eResultCode;
							}
						});

					entityIt = it->second.erase(entityIt);
				}
				else
				{
					++entityIt;
				}
			}

			if (it->second.empty())
			{
				it = request.values.erase(it);
				continue;
			}
		}

		++it;
	}

	if (!request.values.empty())
	{
		return AsyncModifySnapshotValues(std::move(request), std::move(callback));
	}

	SCEvt_ResourceContainerModifyFreeFormValueResponse response;
	response.eResultCode = resultCode;
	const uint64 id = (resultCode != EResourceContainerResult::Success) ? kInvalidResourceContainerRequestId : IncrementRequestId();
	response.requestId = id;

	gEnv->pCargoSystem->QueueDeferredCallback(
		[response = std::move(response), callback = std::move(callback)](int) mutable
		{
			callback(std::move(response));
		},
		1u);

	return id;
}

uint64 IEntityComponentResourceContainer::AsyncModifyValueMaps(SResourceContainerModifyMapValuesRequest&& request)
{
	TComponentPtr<IComponent> requestingComponent = request.pRequestingComponent;
	return AsyncModifyValueMaps(
		std::move(request),
		[requestingComponent](SCEvt_ResourceContainerModifyFreeFormValueResponse&& response)
		{
			if (requestingComponent)
			{
				gEnv->pEntitySystem->QueueEventToComponent(requestingComponent.get(), response);
			}
		});
}

uint64 IEntityComponentResourceContainer::AsyncGetResourceValueMaps(
	const SInventoryId inventory,
	const TResourceClassEntityMap& resourceValueMapsRequests,
	TComponentPtr<IComponent> pRequestingComponent)
{
	if (!pRequestingComponent)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR({ ETraceTag::Resource }, "$$ null", "Requesting Component");
		}
		return kInvalidResourceContainerRequestId;
	}

	TInventoryResourceClassEntityMap requests;
	requests[inventory] = resourceValueMapsRequests;
	return AsyncGetResourceValueMaps_Impl(requests, pRequestingComponent, CigMoveOnlyFunction<void(SCEvt_ResourceContainerGetResourceValueMapsResponse&&)>());
}

uint64 IEntityComponentResourceContainer::AsyncGetResourceValueMaps_WithCallback(
	const SInventoryId inventory,
	const TResourceClassEntityMap& resourceValueMapsRequests,
	CigMoveOnlyFunction<void(SCEvt_ResourceContainerGetResourceValueMapsResponse&&)>&& callback)
{
	if (!callback)
	{
		if (g_resourceContainerDebug.verbosity >= 1)
		{
			CIG_TRACE_ERROR({ ETraceTag::Resource }, "$$ null", "Callback");
		}
		return kInvalidResourceContainerRequestId;
	}

	TInventoryResourceClassEntityMap requests;
	requests[inventory] = resourceValueMapsRequests;
	return AsyncGetResourceValueMaps_Impl(requests, TComponentPtr<IComponent>(), std::move(callback));
}

uint64 IEntityComponentResourceContainer::AsyncGetResourceValueMaps_Impl(
	const TInventoryResourceClassEntityMap& resourceValueMapsRequests,
	TComponentPtr<IComponent> pRequestingComponent,
	CigMoveOnlyFunction<void(SCEvt_ResourceContainerGetResourceValueMapsResponse&&)>&& callback)
{
	CRY_ASSERT((pRequestingComponent && !callback) || (!pRequestingComponent && callback));

	bool bError = false;
	std::map<EntityId, TResourceValueMap> existingContainerMaps;
	size_t totalRequests = 0;

	for (const std::pair<const SInventoryId, TResourceClassEntityMap>& inventoryEntry : resourceValueMapsRequests)
	{
		const SInventoryId& inventory = inventoryEntry.first;
		const TResourceClassEntityMap& requests = inventoryEntry.second;
		IEntityPtr inventoryEntity = gEnv->pEntitySystem->GetEntityPtr(inventory.GetHolderId());

		for (const std::pair<const CryGUID, std::vector<EntityId>>& classEntry : requests)
		{
			const CryGUID& cryguid = classEntry.first;
			const std::vector<EntityId>& entries = classEntry.second;

			IEntityClass* pResourceContainerClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(cryguid);
			if (pResourceContainerClass == nullptr)
			{
				if (g_resourceContainerDebug.verbosity >= 1)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Resource },
						"[$$] Invalid entity class in resourceContainerEntries!",
						"IEntityComponentResourceContainer::AsyncGetResourceValueMaps_Impl");
				}
				bError = true;
				break;
			}

			if (!pResourceContainerClass->ContainsComponent(GetClassComponentId()))
			{
				if (g_resourceContainerDebug.verbosity >= 1)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Resource },
						"[$$] Entity class [$$] in resourceContainerEntries does not have the Resource Container Component!",
						"IEntityComponentResourceContainer::AsyncGetResourceValueMaps_Impl");
				}
				pResourceContainerClass->GetName();
				bError = true;
				break;
			}

			const SResourceContainerParams* pResourceContainerParams = pResourceContainerClass->GetComponentParams<SResourceContainerParams>(GetClassComponentId());
			if (pResourceContainerParams == nullptr)
			{
				if (g_resourceContainerDebug.verbosity >= 1)
				{
					CIG_TRACE_ERROR(
						{ ETraceTag::Resource },
						"[$$] Entity class [$$] in resourceContainerEntries does not have the Resource Container Params?!",
						"IEntityComponentResourceContainer::AsyncGetResourceValueMaps_Impl",
						pResourceContainerClass->GetName());
				}
				bError = true;
				break;
			}

			totalRequests += entries.size();

			if (pResourceContainerParams->GetMutabilityLevel() == EResourceContainerMutabilityLevel::Static)
			{
				if (pResourceContainerParams->defaultComposition.empty())
				{
					if (g_resourceContainerDebug.verbosity >= 1)
					{
						CIG_TRACE_ERROR(
							{ ETraceTag::Resource },
							"[$$] Resource Container component for entity class [$$] in resourceContainerEntries is marked immutable but has no default composition!",
							"IEntityComponentResourceContainer::AsyncGetResourceValueMaps_Impl",
							pResourceContainerClass->GetName());
					}
					bError = true;
					break;
				}

				TResourceValueMap valueMap;
				valueMap.GetContainer().reserve(pResourceContainerParams->defaultComposition.size());
				SResourceContainerInitArgs initArgs(pResourceContainerParams, INVALID_ENTITYID, eastl::span<const uint32>(), false);
				ResourceContainerUtilities::GenerateValueMapFromDefaultComposition(initArgs, valueMap);

				for (const EntityId& entityId : entries)
				{
					if (entityId == INVALID_ENTITYID)
					{
						if (g_resourceContainerDebug.verbosity >= 1)
						{
							CIG_TRACE_ERROR(
								{ ETraceTag::Resource },
								"[$$] Invalid entity id in resourceContainerEntries!",
								"IEntityComponentResourceContainer::AsyncGetResourceValueMaps_Impl");
						}
						bError = true;
						break;
					}

					existingContainerMaps[entityId] = valueMap;
				}
			}
			else if (inventoryEntity)
			{
				for (const EntityId& entityID : entries)
				{
					TComponentPtr<IEntityComponentResourceContainer> pResourceContainer = IComponent::QueryComponent<IEntityComponentResourceContainer>(entityID);
					if (pResourceContainer)
					{
						pResourceContainer->ReadSerializedResourceMap([&existingContainerMaps, entityID](const TResourceValueMap& map)
						{
							existingContainerMaps[entityID] = map;
						});
					}
				}
			}
		}
	}

	if (bError)
	{
		const uint64 requestId = IncrementRequestId();
		SCEvt_ResourceContainerGetResourceValueMapsResponse evt;
		evt.requestId = requestId;
		evt.eResultCode = EResourceContainerResult::Error_InvalidRequest;

		if (pRequestingComponent)
		{
			gEnv->pEntitySystem->QueueEventToComponent(pRequestingComponent.get(), evt);
		}
		else if (callback)
		{
			gEnv->pCargoSystem->QueueDeferredCallback(
				[evt = std::move(evt), callback = std::move(callback)](int) mutable
				{
					callback(std::move(evt));
				},
				1u);
		}

		return requestId;
	}

	if (existingContainerMaps.size() == totalRequests)
	{
		const uint64 requestId = IncrementRequestId();
		SCEvt_ResourceContainerGetResourceValueMapsResponse rEvent;
		rEvent.requestId = requestId;
		rEvent.eResultCode = EResourceContainerResult::Success;
		rEvent.values = existingContainerMaps;

		if (pRequestingComponent)
		{
			gEnv->pEntitySystem->QueueEventToComponent(pRequestingComponent.get(), rEvent);
		}
		else if (callback)
		{
			gEnv->pCargoSystem->QueueDeferredCallback(
				[rEvent = std::move(rEvent), callback = std::move(callback)](int) mutable
				{
					callback(std::move(rEvent));
				},
				1u);
		}

		return requestId;
	}

	ICIGServicesExternal* pServices = gEnv->pCIGServices->GetExternal();
	IInventoryApi* pInventoryAPI = (pServices != nullptr) ? pServices->GetInventoryApi() : nullptr;
	if (pServices == nullptr || pInventoryAPI == nullptr)
	{
		return kInvalidResourceContainerRequestId;
	}

	const uint64 requestId = IncrementRequestId();
	eastl::vector<CFuture<SResourcePromisePayload>> resFutures;

	for (const std::pair<const SInventoryId, TResourceClassEntityMap>& inventoryEntry : resourceValueMapsRequests)
	{
		const SInventoryId& inventoryId = inventoryEntry.first;
		const TResourceClassEntityMap& requests = inventoryEntry.second;

		std::vector<EntityId, TempAllocator<EntityId>> tmp_entities;
		for (const std::pair<const CryGUID, std::vector<EntityId>>& classEntry : requests)
		{
			for (const EntityId& id : classEntry.second)
			{
				if (!existingContainerMaps.contains(id))
				{
					tmp_entities.push_back(id);
				}
			}
		}

		if (!tmp_entities.empty())
		{
			std::pair<CPromise<SResourcePromisePayload>, CFuture<SResourcePromisePayload>> promisePair = future::MakePromise<SResourcePromisePayload>();
			CPromise<SResourcePromisePayload>& resPromise = promisePair.first;
			CFuture<SResourcePromisePayload>& resFuture = promisePair.second;
			resFutures.push_back(resFuture);

			EntityGraph::SEntityGraphQueryFilterParams filterParams;
			filterParams.SetIncludeSnapshot(true);

			pInventoryAPI->AsyncQueryEntities(inventoryId, tmp_entities, filterParams, PROFILE_GAME_CARGO)
				.OnResolved([promise = std::move(resPromise)](CigResult<EntityGraph::SEntityGraphQueryResult, CigError>&& result) mutable
				{
					SResourcePromisePayload payload;
					payload.eResultCode = EResourceContainerResult::Error_ServiceFailure;

					if (result)
					{
						const EntityGraph::SEntityGraphQueryResult& response = result.GetSuccess();
						if (response.entities.empty())
						{
							if (g_resourceContainerDebug.verbosity >= 1)
							{
								CIG_TRACE_ERROR({ ETraceTag::Resource }, "Failed to find all entities");
							}
						}
						else
						{
							payload.eResultCode = EResourceContainerResult::Success;
							for (const EntityGraph::SEntityNode& node : response.entities)
							{
								IEntityClass* pClass = node.entityData.GetClass();
								if (pClass != nullptr)
								{
									const SResourceContainerParams* pResourceContainerParams = pClass->GetComponentParams<SResourceContainerParams>(GetClassComponentId());
									if (pResourceContainerParams != nullptr)
									{
										SResourceValueState valueState = ResourceContainerUtilities::ValueStateFromSnapshot(pResourceContainerParams, node.snapshot);
										payload.values[node.entityData.GetEntityId()] = valueState.ReadMap();
									}
								}
							}
						}
					}

					promise.Resolve(std::move(payload));
				})
				.Detach();
		}
	}

	future::JoinMultiple(std::move(resFutures))
		.Map([existingContainerMaps = std::move(existingContainerMaps), callback = std::move(callback), pRequestingComponent, requestId](eastl::vector<SResourcePromisePayload>&& payloads) mutable
		{
			SCEvt_ResourceContainerGetResourceValueMapsResponse response;
			response.eResultCode = EResourceContainerResult::Error_ServiceFailure;
			response.values = existingContainerMaps;
			response.requestId = requestId;

			if (payloads.empty())
			{
				if (g_resourceContainerDebug.verbosity >= 1)
				{
					CIG_TRACE_ERROR({ ETraceTag::Resource }, "Failed to find all entities");
				}
			}
			else
			{
				for (const SResourcePromisePayload& payload : payloads)
				{
					response.eResultCode = payload.eResultCode;
					if (response.eResultCode != EResourceContainerResult::Success)
					{
						break;
					}

					for (const std::pair<const EntityId, TResourceValueMap>& entry : payload.values)
					{
						response.values[entry.first] = entry.second;
					}
				}
			}

			if (pRequestingComponent)
			{
				gEnv->pEntitySystem->QueueEventToComponent(pRequestingComponent.get(), response);
			}
			else if (callback)
			{
				gEnv->pCargoSystem->QueueDeferredCallback(
					[resourceResponse = std::move(response), callback = std::move(callback)](int) mutable
					{
						callback(std::move(resourceResponse));
					},
					1u);
			}
		})
		.Detach();

	return requestId;
}
