#pragma once

#include <CryCore/Project/CryModuleDefs.h>
#include <CryCore/Platform/platform.h>
#include <CryCore/Assert/CryAssert.h>
#include <CryCore/CryString.h>
#include <CryCore/Math/Cry_Math.h>
#include <CryCore/Math/Cry_Geo.h>
#include <CryCore/Profiling/CigProfile.h>
#include <CryCore/Tracing/CigTrace.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/IEntitySystem.h>
#include <CrySystem/IConsole.h>
#include <CrySystem/ISystem.h>
#include <CrySystem/ITimer.h>

#include "IComponentPtr.CIGCargoSystem.fwd.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <vector>
