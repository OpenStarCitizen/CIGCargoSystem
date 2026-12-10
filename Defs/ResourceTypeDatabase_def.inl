#pragma once

#include <CryCore/Assert/CryAssert.h>
#include <CryCore/CryFixedString.h>
#include <CryCore/CryString.h>
#include <CryCore/StringHash.h>
#include <CryDataCore/DataCoreArray.h>
#include <CryDataCore/DataCoreOptional.h>
#include <CryDataCore/DataCoreRecordRef.h>
#include <CryDataCore/IDataCore.h>
#include <CryEntitySystem/IEntityComponentSystem.h>
#include <CryLocalization/LocIdentifier.h>
#include <ICIGCargoSystem/CargoUnits.h>
#include <array>
#include <map>
#include <vector>

struct SCEntityClass;
struct SBaseCargoUnit;
struct SResourceType;
struct SResourceTypeGroup;

struct IDensityUnit
{
	virtual float GetGramsPerCubicCentimeter() const = 0;
	virtual float GetKilogramsPerCubicMeter() const = 0;
};

struct SGramsPerCubicCentimeter : public IDensityUnit
{
	SGramsPerCubicCentimeter() = default;
	explicit SGramsPerCubicCentimeter(float gPerCubicCm)
		: gramsPerCubicCentimeter(gPerCubicCm)
	{
	}

	virtual float GetGramsPerCubicCentimeter() const override
	{
		return gramsPerCubicCentimeter;
	}

	virtual float GetKilogramsPerCubicMeter() const override
	{
		return gramsPerCubicCentimeter * 1000.0f;
	}

private:
	float gramsPerCubicCentimeter = 0.0f;
};

struct SKilogramsPerCubicMeter : public IDensityUnit
{
	SKilogramsPerCubicMeter() = default;
	explicit SKilogramsPerCubicMeter(float kgPerCubicM)
		: kilogramsPerCubicMeter(kgPerCubicM)
	{
	}

	virtual float GetGramsPerCubicCentimeter() const override
	{
		return kilogramsPerCubicMeter * 0.001f;
	}

	virtual float GetKilogramsPerCubicMeter() const override
	{
		return kilogramsPerCubicMeter;
	}

private:
	float kilogramsPerCubicMeter = 0.0f;
};

struct SDensityAmount : public IDensityUnit
{
	SDensityAmount() = default;
	explicit SDensityAmount(SGramsPerCubicCentimeter gPerCubicCm)
		: m_kgPerCubicM(gPerCubicCm.GetKilogramsPerCubicMeter())
	{
	}
	explicit SDensityAmount(SKilogramsPerCubicMeter kgPerCubicM)
		: m_kgPerCubicM(kgPerCubicM)
	{
	}

	virtual float GetGramsPerCubicCentimeter() const override
	{
		return m_kgPerCubicM.GetGramsPerCubicCentimeter();
	}

	virtual float GetKilogramsPerCubicMeter() const override
	{
		return m_kgPerCubicM.GetKilogramsPerCubicMeter();
	}

	SDensityAmount operator+(const SDensityAmount& rhs) const;
	SDensityAmount operator-(const SDensityAmount& rhs) const;
	SDensityAmount operator*(const float& rhs) const;
	SDensityAmount operator*(const SDensityAmount& rhs) const;
	SDensityAmount operator/(const float& rhs) const;
	SDensityAmount operator/(const SDensityAmount& rhs) const;
	SDensityAmount& operator+=(const SDensityAmount& rhs);
	SDensityAmount& operator-=(const SDensityAmount& rhs);
	SDensityAmount& operator*=(const float& rhs);
	SDensityAmount& operator*=(const SDensityAmount& rhs);
	SDensityAmount& operator/=(const float& rhs);
	SDensityAmount& operator/=(const SDensityAmount& rhs);
	bool operator==(const SDensityAmount& rhs) const;
	bool operator!=(const SDensityAmount& rhs) const;
	bool operator<=(const SDensityAmount& rhs) const;
	bool operator>=(const SDensityAmount& rhs) const;
	bool operator<(const SDensityAmount& rhs) const;
	bool operator>(const SDensityAmount& rhs) const;

private:
	SKilogramsPerCubicMeter m_kgPerCubicM;
};

struct SResourceTypeDefaultCargoContainers : public IDataCoreStructure
{
	static constexpr std::array<double, 10> sizes = { 0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0, 24.0, 32.0 };

	DataCoreRecordRef<SCEntityClass> one_eighthSCU;
	DataCoreRecordRef<SCEntityClass> one_quarterSCU;
	DataCoreRecordRef<SCEntityClass> one_halfSCU;
	DataCoreRecordRef<SCEntityClass> oneSCU;
	DataCoreRecordRef<SCEntityClass> twoSCU;
	DataCoreRecordRef<SCEntityClass> fourSCU;
	DataCoreRecordRef<SCEntityClass> eightSCU;
	DataCoreRecordRef<SCEntityClass> sixteenSCU;
	DataCoreRecordRef<SCEntityClass> twentyFourSCU;
	DataCoreRecordRef<SCEntityClass> thirtyTwoSCU;

	static const char* TypeName()
	{
		return "SResourceTypeDefaultCargoContainers";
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
		static SRecordCreator<SResourceTypeDefaultCargoContainers> creator;
		static SDataCoreFieldDesc defs[11] =
		{
			{ "one_eighthSCU", offsetof(SResourceTypeDefaultCargoContainers, one_eighthSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "one_quarterSCU", offsetof(SResourceTypeDefaultCargoContainers, one_quarterSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "one_halfSCU", offsetof(SResourceTypeDefaultCargoContainers, one_halfSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "oneSCU", offsetof(SResourceTypeDefaultCargoContainers, oneSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "twoSCU", offsetof(SResourceTypeDefaultCargoContainers, twoSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "fourSCU", offsetof(SResourceTypeDefaultCargoContainers, fourSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "eightSCU", offsetof(SResourceTypeDefaultCargoContainers, eightSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "sixteenSCU", offsetof(SResourceTypeDefaultCargoContainers, sixteenSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "twentyFourSCU", offsetof(SResourceTypeDefaultCargoContainers, twentyFourSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "thirtyTwoSCU", offsetof(SResourceTypeDefaultCargoContainers, thirtyTwoSCU), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 10u, nullptr, bDoPostLoad, sizeof(SResourceTypeDefaultCargoContainers));
	}

	DataCoreRecordRef<SCEntityClass> GetContainerClass(const SCargoAmount& amount) const;
};

struct SResourceTypeProperties : public IDataCoreStructure
{
	DCString name;

	static const char* TypeName()
	{
		return "ResourceTypeProperties";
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
		static SRecordCreator<SResourceTypeProperties> creator;
		static SDataCoreFieldDesc defs[2] =
		{
			{ "name", offsetof(SResourceTypeProperties, name), sizeof(DCString), eDCFT_String, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 1u, nullptr, bDoPostLoad, sizeof(SResourceTypeProperties));
	}
};

struct SResourceTypeVolatility : public SResourceTypeProperties
{
	float volatility = 0.0f;
	float healthDecayPerSecond = 0.0f;

	static const char* TypeName()
	{
		return "ResourceTypeVolatility";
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
		return "ResourceTypeProperties";
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return SResourceTypeProperties::TypeNameHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SResourceTypeVolatility> creator;
		static SDataCoreFieldDesc defs[3] =
		{
			{ "volatility", offsetof(SResourceTypeVolatility, volatility), sizeof(float), eDCFT_Single, false, nullptr },
			{ "healthDecayPerSecond", offsetof(SResourceTypeVolatility, healthDecayPerSecond), sizeof(float), eDCFT_Single, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 2u, "ResourceTypeProperties", bDoPostLoad, sizeof(SResourceTypeVolatility));
	}
};

struct SBaseDensityUnit : public IDataCoreStructure
{
	static const char* TypeName()
	{
		return "BaseDensityUnit";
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
		static SRecordCreator<SBaseDensityUnit> creator;
		static SDataCoreFieldDesc defs[1] = { {} };
		pDC->RegisterStruct(typeName, &creator, defs, 0u, nullptr, bDoPostLoad, sizeof(SBaseDensityUnit));
	}

	virtual SDensityAmount GetDensityAmount() const
	{
		CRY_ASSERT_MESSAGE(false, "'GetDensityAmount()' should never be called from the base struct 'SBaseDensityUnit' %s%d", __FUNCTION__, __LINE__);
		return SDensityAmount();
	}
};

struct SGramsPerCubicCentimeterData : public SBaseDensityUnit
{
	float gramsPerCubicCentimeter = 0.0f;

	static const char* TypeName()
	{
		return "GramsPerCubicCentimeter";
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
		return "BaseDensityUnit";
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return SBaseDensityUnit::TypeNameHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SGramsPerCubicCentimeterData> creator;
		static SDataCoreFieldDesc defs[2] =
		{
			{ "gramsPerCubicCentimeter", offsetof(SGramsPerCubicCentimeterData, gramsPerCubicCentimeter), sizeof(float), eDCFT_Single, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 1u, "BaseDensityUnit", bDoPostLoad, sizeof(SGramsPerCubicCentimeterData));
	}

	virtual SDensityAmount GetDensityAmount() const override
	{
		return SDensityAmount(SGramsPerCubicCentimeter(gramsPerCubicCentimeter));
	}
};

struct SKilogramsPerCubicMeterData : public SBaseDensityUnit
{
	float kilogramsPerCubicMeter = 0.0f;

	static const char* TypeName()
	{
		return "KilogramsPerCubicMeter";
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
		return "BaseDensityUnit";
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return SBaseDensityUnit::TypeNameHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SKilogramsPerCubicMeterData> creator;
		static SDataCoreFieldDesc defs[2] =
		{
			{ "kilogramsPerCubicMeter", offsetof(SKilogramsPerCubicMeterData, kilogramsPerCubicMeter), sizeof(float), eDCFT_Single, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 1u, "BaseDensityUnit", bDoPostLoad, sizeof(SKilogramsPerCubicMeterData));
	}

	virtual SDensityAmount GetDensityAmount() const override
	{
		return SDensityAmount(SKilogramsPerCubicMeter(kilogramsPerCubicMeter));
	}
};

struct SResourceTypeDensityType : public IDataCoreStructure
{
	static const char* TypeName()
	{
		return "ResourceTypeDensityType";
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
		static SRecordCreator<SResourceTypeDensityType> creator;
		static SDataCoreFieldDesc defs[1] = { {} };
		pDC->RegisterStruct(typeName, &creator, defs, 0u, nullptr, bDoPostLoad, sizeof(SResourceTypeDensityType));
	}
};

struct SResourceTypeDensity : public SResourceTypeDensityType
{
	DataCoreOptional<SBaseDensityUnit> densityUnit;

	static const char* TypeName()
	{
		return "ResourceTypeDensity";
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
		return "ResourceTypeDensityType";
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return SResourceTypeDensityType::TypeNameHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SResourceTypeDensity> creator;
		static SDataCoreFieldDesc defs[2] =
		{
			{ "densityUnit", offsetof(SResourceTypeDensity, densityUnit), sizeof(DataCoreOptional<SBaseDensityUnit>), eDCFT_StrongPointer, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 1u, "ResourceTypeDensityType", bDoPostLoad, sizeof(SResourceTypeDensity));
	}
};

struct SResourceTypeMolarMass : public SResourceTypeDensityType
{
	float molarMass = 0.0f;

	static const char* TypeName()
	{
		return "ResourceTypeMolarMass";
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
		return "ResourceTypeDensityType";
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return SResourceTypeDensityType::TypeNameHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SResourceTypeMolarMass> creator;
		static SDataCoreFieldDesc defs[2] =
		{
			{ "molarMass", offsetof(SResourceTypeMolarMass, molarMass), sizeof(float), eDCFT_Single, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 1u, "ResourceTypeDensityType", bDoPostLoad, sizeof(SResourceTypeMolarMass));
	}
};

struct SResourceType : public IDataCoreStructure
{
	CLocIdentifier name;
	CLocIdentifier description;
	DataCoreOptional<SResourceTypeDensityType> densityType;
	DCString defaultThumbnailPath;
	DCString defaultThumbnailPathSVG;
	DataCoreRecordRef<SCEntityClass> rttThumbnailEntityClass;
	DataCoreArray<DataCoreOptional<SResourceTypeProperties>> properties;
	DataCoreRecordRef<SResourceType> refinedVersion;
	bool validateDefaultCargoBox = false;
	DataCoreOptional<SResourceTypeDefaultCargoContainers> defaultCargoContainers;

	static const char* TypeName()
	{
		return "ResourceType";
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
		static SRecordCreator<SResourceType> creator;
		static SDataCoreFieldDesc defs[11] =
		{
			{ "name", offsetof(SResourceType, name), sizeof(CLocIdentifier), eDCFT_LocID, false, nullptr },
			{ "description", offsetof(SResourceType, description), sizeof(CLocIdentifier), eDCFT_LocID, false, nullptr },
			{ "densityType", offsetof(SResourceType, densityType), sizeof(DataCoreOptional<SResourceTypeDensityType>), eDCFT_StrongPointer, false, nullptr },
			{ "defaultThumbnailPath", offsetof(SResourceType, defaultThumbnailPath), sizeof(DCString), eDCFT_String, false, nullptr },
			{ "defaultThumbnailPathSVG", offsetof(SResourceType, defaultThumbnailPathSVG), sizeof(DCString), eDCFT_String, false, nullptr },
			{ "rttThumbnailEntityClass", offsetof(SResourceType, rttThumbnailEntityClass), sizeof(DataCoreRecordRef<SCEntityClass>), eDCFT_Reference, false, nullptr },
			{ "properties", offsetof(SResourceType, properties), sizeof(DataCoreArray<DataCoreOptional<SResourceTypeProperties>>), eDCFT_StrongPointer, true, nullptr },
			{ "refinedVersion", offsetof(SResourceType, refinedVersion), sizeof(DataCoreRecordRef<SResourceType>), eDCFT_Reference, false, nullptr },
			{ "validateDefaultCargoBox", offsetof(SResourceType, validateDefaultCargoBox), sizeof(bool), eDCFT_Boolean, false, nullptr },
			{ "defaultCargoContainers", offsetof(SResourceType, defaultCargoContainers), sizeof(DataCoreOptional<SResourceTypeDefaultCargoContainers>), eDCFT_StrongPointer, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 10u, nullptr, bDoPostLoad, sizeof(SResourceType));
	}

	CryStackStringT<char, 512> GetDebugName() const;
};

struct SResourceTypeGroup : public IDataCoreStructure
{
	CLocIdentifier displayName;
	CLocIdentifier description;
	DCString defaultThumbnailPath;
	DCString defaultThumbnailPathSVG;
	DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>> groups;
	DataCoreArray<DataCoreRecordRef<SResourceType>> resources;

	static const char* TypeName()
	{
		return "ResourceTypeGroup";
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
		static SRecordCreator<SResourceTypeGroup> creator;
		static SDataCoreFieldDesc defs[7] =
		{
			{ "displayName", offsetof(SResourceTypeGroup, displayName), sizeof(CLocIdentifier), eDCFT_LocID, false, nullptr },
			{ "description", offsetof(SResourceTypeGroup, description), sizeof(CLocIdentifier), eDCFT_LocID, false, nullptr },
			{ "defaultThumbnailPath", offsetof(SResourceTypeGroup, defaultThumbnailPath), sizeof(DCString), eDCFT_String, false, nullptr },
			{ "defaultThumbnailPathSVG", offsetof(SResourceTypeGroup, defaultThumbnailPathSVG), sizeof(DCString), eDCFT_String, false, nullptr },
			{ "groups", offsetof(SResourceTypeGroup, groups), sizeof(DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>>), eDCFT_Reference, true, nullptr },
			{ "resources", offsetof(SResourceTypeGroup, resources), sizeof(DataCoreArray<DataCoreRecordRef<SResourceType>>), eDCFT_Reference, true, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 6u, nullptr, bDoPostLoad, sizeof(SResourceTypeGroup));
	}
};

struct SResourceTypeDatabase : public IDataCoreStructure
{
	DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>> groups;
	std::map<DataCoreRecordRef<SResourceType>, std::vector<DataCoreRecordRef<SResourceTypeGroup>>> resourceToGroupsMap;

	static const char* TypeName()
	{
		return "ResourceTypeDatabase";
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
		static SRecordCreator<SResourceTypeDatabase> creator;
		static SDataCoreFieldDesc defs[2] =
		{
			{ "groups", offsetof(SResourceTypeDatabase, groups), sizeof(DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>>), eDCFT_Reference, true, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 1u, nullptr, bDoPostLoad, sizeof(SResourceTypeDatabase));
	}

	virtual void PostLoadGroupHierarchyRecursive(
		const DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>>& groupList,
		std::vector<DataCoreRecordRef<SResourceTypeGroup>>& groupsSoFar)
	{
		for (const DataCoreRecordRef<SResourceTypeGroup>& groupRef : groupList)
		{
			const SResourceTypeGroup* pGroup = groupRef.Get();
			if (pGroup != nullptr)
			{
				groupsSoFar.push_back(groupRef);
				for (const DataCoreRecordRef<SResourceType>& resourceRef : pGroup->resources)
				{
					resourceToGroupsMap[resourceRef] = groupsSoFar;
				}
				PostLoadGroupHierarchyRecursive(pGroup->groups, groupsSoFar);
				groupsSoFar.pop_back();
			}
		}
	}

	virtual void PostLoad() override
	{
		std::vector<DataCoreRecordRef<SResourceTypeGroup>> groupsSoFar;
		PostLoadGroupHierarchyRecursive(groups, groupsSoFar);
	}
};

struct SResourceContainerDefaultCompositionEntry : public IDataCoreStructure
{
	DataCoreRecordRef<SResourceType> entry;
	float weight = 0.0f;

	static const char* TypeName()
	{
		return "ResourceContainerDefaultCompositionEntry";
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
		static SRecordCreator<SResourceContainerDefaultCompositionEntry> creator;
		static SDataCoreFieldDesc defs[3] =
		{
			{ "entry", offsetof(SResourceContainerDefaultCompositionEntry, entry), sizeof(DataCoreRecordRef<SResourceType>), eDCFT_Reference, false, nullptr },
			{ "weight", offsetof(SResourceContainerDefaultCompositionEntry, weight), sizeof(float), eDCFT_Single, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 2u, nullptr, bDoPostLoad, sizeof(SResourceContainerDefaultCompositionEntry));
	}
};

enum class EResourceContainerMutabilityLevel : uint8
{
	Static = 0,
	ReadOnly = 1,
	ReadWrite = 2,
	LAST = 3,
	FIRST = 0,
	COUNT = 3,
	UNDEFINED = 3
};

namespace SResourceContainerMutabilityLevel
{
	inline std::map<CryStringT<char>, int>* DataCoreGetEnums()
	{
		static std::map<CryStringT<char>, int> values =
		{
			{ "Static", static_cast<int>(EResourceContainerMutabilityLevel::Static) },
			{ "ReadOnly", static_cast<int>(EResourceContainerMutabilityLevel::ReadOnly) },
			{ "ReadWrite", static_cast<int>(EResourceContainerMutabilityLevel::ReadWrite) }
		};
		return &values;
	}
}

struct SResourceContainerParams : public SDataCoreComponentParams
{
	DataCoreOptional<SBaseCargoUnit> capacity;
	bool legacyImmutable = false;
	EResourceContainerMutabilityLevel mutabilityLevel = EResourceContainerMutabilityLevel::Static;
	bool generateRandomQuality = false;
	DataCoreArray<DataCoreRecordRef<SResourceType>> inclusiveResources;
	DataCoreArray<DataCoreRecordRef<SResourceType>> exclusiveResources;
	DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>> inclusiveGroups;
	DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>> exclusiveGroups;
	DataCoreArray<SResourceContainerDefaultCompositionEntry> defaultComposition;
	float defaultCompositionFillFactor = 0.0f;
	bool hideFromUI = false;

	static const char* TypeName()
	{
		return "ResourceContainer";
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
		return "DataForgeComponentParams";
	}

	virtual const char* GetInheritsFromName() const override
	{
		return InheritsFromName();
	}

	static const CStringHash InheritsFromNameHash()
	{
		return SDataCoreComponentParams::TypeNameHash();
	}

	virtual const CStringHash GetInheritsFromNameHash() const override
	{
		return InheritsFromNameHash();
	}

	static void Register(const char* typeName, IDataCore* pDC, bool bDoPostLoad)
	{
		static SRecordCreator<SResourceContainerParams> creator;
		static SDataCoreFieldDesc defs[12] =
		{
			{ "capacity", offsetof(SResourceContainerParams, capacity), sizeof(DataCoreOptional<SBaseCargoUnit>), eDCFT_StrongPointer, false, nullptr },
			{ "immutable", offsetof(SResourceContainerParams, legacyImmutable), sizeof(bool), eDCFT_Boolean, false, nullptr },
			{ "mutabilityLevel", offsetof(SResourceContainerParams, mutabilityLevel), sizeof(EResourceContainerMutabilityLevel), eDCFT_Enum, false, nullptr },
			{ "generateRandomQuality", offsetof(SResourceContainerParams, generateRandomQuality), sizeof(bool), eDCFT_Boolean, false, nullptr },
			{ "inclusiveResources", offsetof(SResourceContainerParams, inclusiveResources), sizeof(DataCoreArray<DataCoreRecordRef<SResourceType>>), eDCFT_Reference, true, nullptr },
			{ "exclusiveResources", offsetof(SResourceContainerParams, exclusiveResources), sizeof(DataCoreArray<DataCoreRecordRef<SResourceType>>), eDCFT_Reference, true, nullptr },
			{ "inclusiveGroups", offsetof(SResourceContainerParams, inclusiveGroups), sizeof(DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>>), eDCFT_Reference, true, nullptr },
			{ "exclusiveGroups", offsetof(SResourceContainerParams, exclusiveGroups), sizeof(DataCoreArray<DataCoreRecordRef<SResourceTypeGroup>>), eDCFT_Reference, true, nullptr },
			{ "defaultComposition", offsetof(SResourceContainerParams, defaultComposition), sizeof(DataCoreArray<SResourceContainerDefaultCompositionEntry>), eDCFT_Class, true, nullptr },
			{ "defaultCompositionFillFactor", offsetof(SResourceContainerParams, defaultCompositionFillFactor), sizeof(float), eDCFT_Single, false, nullptr },
			{ "hideFromUI", offsetof(SResourceContainerParams, hideFromUI), sizeof(bool), eDCFT_Boolean, false, nullptr },
			{}
		};
		pDC->RegisterStruct(typeName, &creator, defs, 11u, "DataForgeComponentParams", bDoPostLoad, sizeof(SResourceContainerParams));
	}

	virtual CIGInplaceTrie<EComponentTypeIndex>::SEntry GetComponentIdFromRecord() const override
	{
		return gEnv->pEntityComponentSystem->GetComponentId("EntityComponentResourceContainer");
	}

	EResourceContainerMutabilityLevel GetMutabilityLevel() const
	{
		return legacyImmutable ? EResourceContainerMutabilityLevel::Static : mutabilityLevel;
	}

	bool AcceptsResource(CryGUID resourceGUID) const;
};
