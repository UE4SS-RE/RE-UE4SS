#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <unordered_map>

#include <DynamicOutput/DynamicOutput.hpp>
#include <ExceptionHandling.hpp>
#include <Helpers/String.hpp>
#include <ReferenceSearch.hpp>
#include <UE4SSRuntime.hpp>
#include <Unreal/CoreUObject/UObject/Class.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Unreal/Engine/UDataTable.hpp>
#include <Unreal/Hooks/Hooks.hpp>
#include <Unreal/PersistentObjectPtrStorage.hpp>
#include <Unreal/Property/FOptionalProperty.hpp>
#include <Unreal/ScriptContainerLayout.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/UObjectArray.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/UnrealFlags.hpp>
#include <Unreal/UnrealVersion.hpp>
#include <fmt/format.h>

namespace RC
{
    using namespace RC::Unreal;

    static constexpr auto SliceDuration = std::chrono::milliseconds{4};
    static constexpr int32_t NumObjectsBetweenTimeChecks = 64;
    static constexpr size_t MaxPathParts = 128;

    auto reference_kind_to_string(ReferenceKind kind) -> const char*
    {
        switch (kind)
        {
        case ReferenceKind::Strong:
            return "Strong";
        case ReferenceKind::Weak:
            return "Weak";
        case ReferenceKind::Soft:
            return "Soft";
        case ReferenceKind::Lazy:
            return "Lazy";
        case ReferenceKind::Interface:
            return "Interface";
        case ReferenceKind::Delegate:
            return "Delegate";
        case ReferenceKind::Script:
            return "Script";
        case ReferenceKind::Outer:
            return "Outer";
        case ReferenceKind::Max:
            break;
        }
        return "Unknown";
    }

    TrackedObject::TrackedObject(UObject* in_object) : object(in_object), index(in_object->GetInternalIndex()), name(in_object->GetNamePrivate())
    {
    }

    auto TrackedObject::is_alive() const -> bool
    {
        // The object can't be read until the object array shows that it still exists.
        const auto* item = object ? FUObjectArray::IndexToObject(index) : nullptr;
        return item && item->GetUObject() == object && !item->IsUnreachable() && object->GetNamePrivate() == name;
    }

    static auto to_lower_ascii(std::string string) -> std::string
    {
        std::ranges::transform(string, string.begin(), [](char c) {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
        });
        return string;
    }

    // What the search needs to know about the target to recognize soft references to it.
    // Soft references are matched by path because they often haven't been resolved to an object yet.
    struct ReferenceSearch::TargetInfo
    {
        enum class SoftPathType : uint8_t
        {
            Unknown,
            // Before 4.18, one string with the whole path.
            String,
            // 4.18 to 5.0, one name with the package and asset, then a string with the rest.
            Name,
            // 5.1+, separate names for the package and asset, then a string with the rest.
            TopLevelAssetPath,
        };

        SoftPathType soft_path_type{};
        int32_t soft_path_offset{};
        FName package_name{};
        FName asset_name{};
        FName asset_path_name{};
        std::string sub_path{};
        std::string full_path{};
        UStruct* soft_object_path_struct{};
        UStruct* instanced_struct{};
        FName script_references_name{};

        explicit TargetInfo(UObject* target)
        {
            std::vector<UObject*> outers{};
            for (auto* outer = target; outer; outer = outer->GetOuterPrivate())
            {
                outers.insert(outers.begin(), outer);
            }

            package_name = outers[0]->GetNamePrivate();
            auto asset_path = outers[0]->GetName();
            if (outers.size() > 1)
            {
                asset_name = outers[1]->GetNamePrivate();
                asset_path += STR(".") + outers[1]->GetName();
            }
            for (size_t i = 2; i < outers.size(); ++i)
            {
                sub_path += (i > 2 ? "." : "") + to_string(outers[i]->GetName());
            }
            sub_path = to_lower_ascii(std::move(sub_path));
            full_path = to_lower_ascii(to_string(asset_path)) + (sub_path.empty() ? "" : ":" + sub_path);

            const auto find_struct = [](const CharType* path) {
                return static_cast<UStruct*>(UObjectGlobals::StaticFindObject<UObject*>(nullptr, nullptr, path));
            };
            if (Version::IsBelow(4, 18))
            {
                soft_path_type = SoftPathType::String;
                // The path is after a weak pointer and a tag.
                soft_path_offset = 16;
                soft_object_path_struct = find_struct(STR("/Script/CoreUObject.StringAssetReference"));
            }
            else
            {
                soft_object_path_struct = find_struct(STR("/Script/CoreUObject.SoftObjectPath"));
                // If the name doesn't exist then nothing can have a soft reference to the target.
                asset_path_name = FName(asset_path, FNAME_Find);
                try
                {
                    soft_path_offset = FSoftObjectPtr::GetLayout().ObjectIDOffset;
                    soft_path_type = FSoftObjectPath::GetLayout().bUsesTopLevelAssetPath ? SoftPathType::TopLevelAssetPath : SoftPathType::Name;
                }
                catch (const std::exception& e)
                {
                    // The layout isn't supported, so only soft references that have been resolved can be found.
                    UE4SS_ERROR_OUTPUTTER()
                }
            }
            if (Version::IsAtLeast(5, 0))
            {
                instanced_struct = find_struct(STR("/Script/CoreUObject.InstancedStruct"));
                if (!instanced_struct)
                {
                    instanced_struct = find_struct(STR("/Script/StructUtils.InstancedStruct"));
                }
            }
            script_references_name = FName(STR("ScriptAndPropertyObjectReferences"), FNAME_Find);
        }
    };

    // Looks for references to the target in one object at a time.
    // Must only be used on the game thread, and must not be kept between ticks.
    // It holds pointers to classes and properties, which the garbage collector can destroy between ticks.
    class ReferenceScanner
    {
      private:
        enum class StepType : uint8_t
        {
            Strong,
            Weak,
            Lazy,
            Soft,
            SoftPath,
            Interface,
            Delegate,
            MulticastDelegate,
            SparseDelegate,
            Struct,
            InstancedStruct,
            Array,
            Set,
            Map,
            Optional,
        };

        struct Plan;

        // How to read one property that can hold references.
        struct Step
        {
            StepType type{};
            FProperty* property{};
            int32_t offset{};
            int32_t element_size{};
            int32_t array_dim{1};
            // For structs.
            const Plan* struct_plan{};
            // The elements of arrays, sets and optionals, and the keys of maps.
            std::unique_ptr<Step> inner{};
            // The values of maps.
            std::unique_ptr<Step> value{};
            // For sets and maps.
            FScriptMapLayout layout{};
        };

        // The properties of a class or struct that can hold references.
        // Most properties can't hold any, so this avoids looking at them again for every object.
        struct Plan
        {
            // The closest super struct that has properties that can hold references.
            const Plan* super{};
            std::vector<Step> steps{};
            // False while the steps are being added, which matters for structs that contain themselves in an array.
            bool is_complete{};

            auto can_hold_references() const -> bool
            {
                return !is_complete || !steps.empty() || (super && super->can_hold_references());
            }
        };

        struct ClassInfo
        {
            const Plan* plan{};
            bool is_property{};
            bool is_struct{};
            bool is_data_table{};
        };

        struct PathPart
        {
            const FProperty* property{};
            const char* text{};
            int32_t index{-1};
            FName row_name{};
        };

        // Adds a part to the path for as long as this exists.
        class PathScope
        {
          private:
            std::vector<PathPart>& m_path;

          public:
            PathScope(std::vector<PathPart>& path, PathPart part) : m_path(path)
            {
                m_path.emplace_back(part);
            }
            ~PathScope()
            {
                m_path.pop_back();
            }
            PathScope(const PathScope&) = delete;
            PathScope& operator=(const PathScope&) = delete;
        };

      private:
        const TrackedObject& m_target;
        const ReferenceSearch::TargetInfo& m_target_info;
        int32_t m_target_serial_number{};
        std::unordered_map<UStruct*, std::unique_ptr<Plan>> m_plans{};
        std::unordered_map<UClass*, ClassInfo> m_class_infos{};
        std::vector<PathPart> m_path{};
        UObject* m_object{};
        std::string m_object_name{};
        bool m_is_default_object{};
        // Indexes into m_references for the current object, by kind and property path without array indexes.
        std::unordered_map<std::string, size_t> m_object_references{};

      public:
        std::vector<ObjectReference> m_references{};

      public:
        ReferenceScanner(const TrackedObject& target, const ReferenceSearch::TargetInfo& target_info) : m_target(target), m_target_info(target_info)
        {
            if (Version::IsAtLeast(4, 11))
            {
                m_target_serial_number = FUObjectArray::IndexToObject(target.index)->GetSerialNumber();
            }
        }

        auto scan_object(int32_t index) -> void
        {
            const auto* item = FUObjectArray::IndexToObject(index);
            if (!item || item->IsUnreachable())
            {
                return;
            }
            // Other threads can be writing to these objects.
            if (item->HasAnyFlags(EInternalObjectFlags::Async | EInternalObjectFlags::AsyncLoading | EInternalObjectFlags::PendingConstruction))
            {
                return;
            }
            auto* object = item->GetUObject();
            auto* uclass = object->GetClassPrivate();
            if (object == m_target.object || !uclass)
            {
                return;
            }
            if (object->HasAnyFlags(static_cast<EObjectFlags>(RF_NeedInitialization | RF_NeedLoad | RF_BeginDestroyed | RF_FinishDestroyed)))
            {
                return;
            }

            const auto& class_info = get_class_info(uclass);
            if (class_info.is_property)
            {
                return;
            }

            m_object = object;
            m_object_name.clear();
            m_object_references.clear();
            m_is_default_object = object->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject));

            if (object->GetOuterPrivate() == m_target.object)
            {
                add_reference(ReferenceKind::Outer);
            }
            if (class_info.is_struct)
            {
                scan_script_references(static_cast<UStruct*>(object));
            }
            if (class_info.plan->can_hold_references())
            {
                scan_plan(*class_info.plan, reinterpret_cast<uint8_t*>(object));
            }
            if (class_info.is_data_table)
            {
                scan_data_table(static_cast<UDataTable*>(object));
            }
        }

      private:
        auto get_class_info(UClass* uclass) -> const ClassInfo&
        {
            auto [it, was_added] = m_class_infos.try_emplace(uclass);
            if (was_added)
            {
                auto* data_table_class = UDataTable::StaticClass();
                it->second.plan = &get_plan(uclass);
                it->second.is_property = Version::IsBelow(4, 25) && uclass->HasAnyCastFlag(CASTCLASS_FProperty);
                it->second.is_struct = uclass->HasAnyCastFlag(CASTCLASS_UStruct);
                it->second.is_data_table = data_table_class && uclass->IsChildOf(data_table_class);
            }
            return it->second;
        }

        auto get_plan(UStruct* ustruct) -> const Plan&
        {
            auto& stored_plan = m_plans[ustruct];
            if (stored_plan)
            {
                return *stored_plan;
            }
            stored_plan = std::make_unique<Plan>();
            auto& plan = *stored_plan;

            // The contents of these two aren't visible to reflection in every engine version.
            if (ustruct == m_target_info.soft_object_path_struct)
            {
                plan.steps.emplace_back(Step{.type = StepType::SoftPath});
            }
            else if (ustruct == m_target_info.instanced_struct)
            {
                plan.steps.emplace_back(Step{.type = StepType::InstancedStruct});
            }
            else
            {
                if (UStruct* super_struct = ustruct->GetSuperStruct())
                {
                    plan.super = &get_plan(super_struct);
                    while (plan.super && plan.super->is_complete && plan.super->steps.empty())
                    {
                        plan.super = plan.super->super;
                    }
                }
                for (FProperty* property : TFieldRange<FProperty>(ustruct, EFieldIterationFlags::IncludeDeprecated))
                {
                    // Some engine versions have a property for this array, and 'scan_script_references' already looks at it.
                    if (property->GetFName() == m_target_info.script_references_name)
                    {
                        continue;
                    }
                    if (auto step = make_step(property))
                    {
                        plan.steps.emplace_back(std::move(*step));
                    }
                }
            }
            plan.is_complete = true;
            return plan;
        }

        auto make_inner_step(FProperty* property) -> std::unique_ptr<Step>
        {
            auto step = property ? make_step(property) : std::nullopt;
            return step ? std::make_unique<Step>(std::move(*step)) : nullptr;
        }

        // Returns nothing if the property can't hold references.
        auto make_step(FProperty* property) -> std::optional<Step>
        {
            Step step{
                    .property = property,
                    .offset = property->GetOffset_Internal(),
                    .element_size = property->GetElementSize(),
                    .array_dim = property->GetArrayDim(),
            };
            const auto property_class = property->GetClass();

            if (property_class.HasAnyCastFlags(CASTCLASS_FObjectProperty))
            {
                step.type = StepType::Strong;
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FWeakObjectProperty))
            {
                step.type = StepType::Weak;
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FLazyObjectProperty))
            {
                step.type = StepType::Lazy;
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FSoftObjectProperty))
            {
                step.type = StepType::Soft;
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FInterfaceProperty))
            {
                step.type = StepType::Interface;
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FDelegateProperty))
            {
                step.type = StepType::Delegate;
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FMulticastSparseDelegateProperty))
            {
                step.type = StepType::SparseDelegate;
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FMulticastDelegateProperty))
            {
                step.type = StepType::MulticastDelegate;
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FStructProperty))
            {
                step.type = StepType::Struct;
                UScriptStruct* value_struct = static_cast<FStructProperty*>(property)->GetStruct();
                step.struct_plan = value_struct ? &get_plan(value_struct) : nullptr;
                if (!step.struct_plan || !step.struct_plan->can_hold_references())
                {
                    return std::nullopt;
                }
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FArrayProperty))
            {
                step.type = StepType::Array;
                step.inner = make_inner_step(static_cast<FArrayProperty*>(property)->GetInner());
                if (!step.inner)
                {
                    return std::nullopt;
                }
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FSetProperty))
            {
                step.type = StepType::Set;
                FProperty* element_property = static_cast<FSetProperty*>(property)->GetElementProp();
                step.inner = make_inner_step(element_property);
                if (!step.inner)
                {
                    return std::nullopt;
                }
                step.layout.SetLayout = ScriptContainerLayout::ComputeSetLayout(element_property);
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FMapProperty))
            {
                step.type = StepType::Map;
                FProperty* key_property = static_cast<FMapProperty*>(property)->GetKeyProp();
                FProperty* value_property = static_cast<FMapProperty*>(property)->GetValueProp();
                if (!key_property || !value_property)
                {
                    return std::nullopt;
                }
                step.inner = make_inner_step(key_property);
                step.value = make_inner_step(value_property);
                if (!step.inner && !step.value)
                {
                    return std::nullopt;
                }
                step.layout = ScriptContainerLayout::ComputeMapLayout(key_property, value_property);
            }
            else if (property_class.HasAnyCastFlags(CASTCLASS_FOptionalProperty))
            {
                step.type = StepType::Optional;
                step.inner = make_inner_step(static_cast<FOptionalProperty*>(property)->GetValueProperty());
                if (!step.inner)
                {
                    return std::nullopt;
                }
            }
            else
            {
                return std::nullopt;
            }
            return step;
        }

      private:
        auto scan_plan(const Plan& plan, uint8_t* container) -> void
        {
            if (m_path.size() > MaxPathParts)
            {
                return;
            }
            for (const auto* current_plan = &plan; current_plan; current_plan = current_plan->super)
            {
                for (const auto& step : current_plan->steps)
                {
                    if (step.property)
                    {
                        PathScope scope{m_path, {.property = step.property}};
                        scan_step(step, container + step.offset);
                    }
                    else
                    {
                        scan_value(step, container);
                    }
                }
            }
        }

        auto scan_step(const Step& step, uint8_t* data) -> void
        {
            if (step.array_dim <= 1)
            {
                scan_value(step, data);
                return;
            }
            for (int32_t i = 0; i < step.array_dim; ++i)
            {
                PathScope scope{m_path, {.index = i}};
                scan_value(step, data + static_cast<size_t>(i) * step.element_size);
            }
        }

        auto scan_value(const Step& step, uint8_t* data) -> void
        {
            switch (step.type)
            {
            case StepType::Strong:
                if (matches_pointer(data))
                {
                    add_reference(ReferenceKind::Strong);
                }
                break;
            case StepType::Weak:
                if (matches_weak_pointer(data))
                {
                    add_reference(ReferenceKind::Weak);
                }
                break;
            case StepType::Lazy:
                if (matches_weak_pointer(data))
                {
                    add_reference(ReferenceKind::Lazy);
                }
                break;
            case StepType::Soft:
                if (matches_weak_pointer(data) || matches_soft_path(data + m_target_info.soft_path_offset))
                {
                    add_reference(ReferenceKind::Soft);
                }
                break;
            case StepType::SoftPath:
                if (matches_soft_path(data))
                {
                    add_reference(ReferenceKind::Soft);
                }
                break;
            case StepType::Interface:
                // The first member of FScriptInterface is the object.
                if (matches_pointer(data))
                {
                    add_reference(ReferenceKind::Interface);
                }
                break;
            case StepType::Delegate:
                scan_delegate(data);
                break;
            case StepType::MulticastDelegate:
                scan_invocation_list(data);
                break;
            case StepType::SparseDelegate:
                if (reinterpret_cast<const FSparseDelegate*>(data)->IsBound())
                {
                    if (const auto* delegate = static_cast<FMulticastDelegateProperty*>(step.property)->GetMulticastDelegate(data))
                    {
                        scan_invocation_list(&delegate->InvocationList);
                    }
                }
                break;
            case StepType::Struct:
                scan_plan(*step.struct_plan, data);
                break;
            case StepType::InstancedStruct:
                scan_instanced_struct(data);
                break;
            case StepType::Array:
                scan_array(step, data);
                break;
            case StepType::Set:
                scan_set(step, data);
                break;
            case StepType::Map:
                scan_map(step, data);
                break;
            case StepType::Optional:
                if (is_optional_set(step, data))
                {
                    scan_step(*step.inner, data);
                }
                break;
            }
        }

        auto scan_delegate(const uint8_t* data) -> void
        {
            if (!matches_weak_pointer(data))
            {
                return;
            }
            FName function_name{};
            std::memcpy(&function_name, data + sizeof(FWeakObjectPtr), std::min(sizeof(FName), static_cast<size_t>(FName::StaticSize())));
            add_reference(ReferenceKind::Delegate, fmt::format(" ({})", to_string(function_name.ToString())));
        }

        auto scan_invocation_list(const void* data) -> void
        {
            const auto& invocation_list = *static_cast<const FScriptArray*>(data);
            const auto* delegates = static_cast<const uint8_t*>(invocation_list.GetData());
            if (!delegates)
            {
                return;
            }
            const auto delegate_size = sizeof(FWeakObjectPtr) + FName::StaticSize();
            for (int32_t i = 0; i < invocation_list.NumUnchecked(); ++i)
            {
                PathScope scope{m_path, {.index = i}};
                scan_delegate(delegates + static_cast<size_t>(i) * delegate_size);
            }
        }

        auto scan_instanced_struct(const uint8_t* data) -> void
        {
            // FInstancedStruct is a pointer to the struct type followed by a pointer to the value.
            UScriptStruct* value_struct{};
            uint8_t* value{};
            std::memcpy(&value_struct, data, sizeof(value_struct));
            std::memcpy(&value, data + sizeof(value_struct), sizeof(value));
            if (matches_pointer(data))
            {
                PathScope scope{m_path, {.text = "ScriptStruct"}};
                add_reference(ReferenceKind::Strong);
            }
            if (!value_struct || !value)
            {
                return;
            }
            if (const auto& plan = get_plan(value_struct); plan.can_hold_references())
            {
                scan_plan(plan, value);
            }
        }

        auto scan_array(const Step& step, const uint8_t* data) -> void
        {
            FScriptArrayHelper array{static_cast<FArrayProperty*>(step.property), data};
            const auto num = array.NumUnchecked();
            auto* elements = num > 0 ? array.GetRawPtr() : nullptr;
            if (!elements)
            {
                return;
            }
            for (int32_t i = 0; i < num; ++i)
            {
                PathScope scope{m_path, {.index = i}};
                scan_step(*step.inner, elements + static_cast<size_t>(i) * step.inner->element_size);
            }
        }

        auto scan_set(const Step& step, uint8_t* data) -> void
        {
            auto& set = *reinterpret_cast<FScriptSet*>(data);
            for (int32_t i = 0; i < set.GetMaxIndex(); ++i)
            {
                if (set.IsValidIndex(i))
                {
                    PathScope scope{m_path, {.index = i}};
                    scan_step(*step.inner, static_cast<uint8_t*>(set.GetData(i, step.layout.SetLayout)));
                }
            }
        }

        auto scan_map(const Step& step, uint8_t* data) -> void
        {
            auto& map = *reinterpret_cast<FScriptMap*>(data);
            for (int32_t i = 0; i < map.GetMaxIndex(); ++i)
            {
                if (!map.IsValidIndex(i))
                {
                    continue;
                }
                auto* pair = static_cast<uint8_t*>(map.GetData(i, step.layout));
                PathScope scope{m_path, {.index = i}};
                if (step.inner)
                {
                    PathScope key_scope{m_path, {.text = "Key"}};
                    scan_step(*step.inner, pair);
                }
                if (step.value)
                {
                    PathScope value_scope{m_path, {.text = "Value"}};
                    scan_step(*step.value, pair + step.value->offset);
                }
            }
        }

        // The rows aren't visible to reflection.
        auto scan_data_table(UDataTable* data_table) -> void
        {
            UScriptStruct* row_struct = data_table->GetRowStruct();
            if (!row_struct)
            {
                return;
            }
            const auto& plan = get_plan(row_struct);
            if (!plan.can_hold_references())
            {
                return;
            }

            // The size of the row name depends on the engine, so the layout of the map can't be known at compile time.
            FScriptMapLayout layout{};
            layout.ValueOffset = ScriptContainerLayout::AlignUp(FName::StaticSize(), alignof(uint8_t*));
            layout.SetLayout.Size = ScriptContainerLayout::AlignUp(layout.ValueOffset + sizeof(uint8_t*) + sizeof(int32_t) * 2, alignof(uint8_t*));
            layout.SetLayout.SparseArrayLayout.Size = layout.SetLayout.Size;
            layout.SetLayout.SparseArrayLayout.Alignment = alignof(uint8_t*);

            auto& rows = *reinterpret_cast<FScriptMap*>(&data_table->GetRowMap());
            for (int32_t i = 0; i < rows.GetMaxIndex(); ++i)
            {
                if (!rows.IsValidIndex(i))
                {
                    continue;
                }
                const auto* pair = static_cast<const uint8_t*>(rows.GetData(i, layout));
                PathPart row_part{.text = "Rows"};
                std::memcpy(&row_part.row_name, pair, std::min(sizeof(FName), static_cast<size_t>(FName::StaticSize())));
                uint8_t* row{};
                std::memcpy(&row, pair + layout.ValueOffset, sizeof(row));
                if (row)
                {
                    PathScope scope{m_path, row_part};
                    scan_plan(plan, row);
                }
            }
        }

        // Objects that are used by the bytecode of functions.
        // From 4.25 this also has the types of properties, except for native types.
        auto scan_script_references(UStruct* ustruct) -> void
        {
            static const bool s_has_property_references = UStruct::MemberOffsets.contains(STR("ScriptAndPropertyObjectReferences"));
            const auto& references = s_has_property_references ? reinterpret_cast<const FScriptArray&>(ustruct->GetScriptAndPropertyObjectReferences())
                                                               : reinterpret_cast<const FScriptArray&>(ustruct->GetScriptObjectReferences());
            const auto* objects = static_cast<const uint8_t*>(references.GetData());
            if (!objects)
            {
                return;
            }
            for (int32_t i = 0; i < references.NumUnchecked(); ++i)
            {
                if (matches_pointer(objects + static_cast<size_t>(i) * sizeof(UObject*)))
                {
                    add_reference(ReferenceKind::Script);
                    return;
                }
            }
        }

      private:
        static auto is_optional_set(const Step& step, const uint8_t* data) -> bool
        {
            const auto value_size = step.inner->element_size;
            if (step.element_size > value_size)
            {
                // There is a bool after the value.
                return data[value_size] != 0;
            }
            // The value has a state of its own that means that it isn't set.
            // Before 5.5 this only happens for object pointers, where null means that it isn't set.
            return Version::IsBelow(5, 5) || step.inner->property->IsIntrusiveOptionalValueSet(data);
        }

        auto matches_pointer(const uint8_t* data) const -> bool
        {
            UObject* object{};
            std::memcpy(&object, data, sizeof(object));
            return object == m_target.object;
        }

        auto matches_weak_pointer(const uint8_t* data) const -> bool
        {
            int32_t object_index{};
            int32_t serial_number{};
            std::memcpy(&object_index, data, sizeof(object_index));
            std::memcpy(&serial_number, data + sizeof(object_index), sizeof(serial_number));
            if (serial_number == 0 || object_index != m_target.index)
            {
                return false;
            }
            // Before 4.11 the object array has no serial numbers to compare with.
            return Version::IsBelow(4, 11) || serial_number == m_target_serial_number;
        }

        auto matches_soft_path(const uint8_t* data) const -> bool
        {
            using SoftPathType = ReferenceSearch::TargetInfo::SoftPathType;

            if (m_target_info.soft_path_type == SoftPathType::Unknown)
            {
                return false;
            }
            if (m_target_info.soft_path_type == SoftPathType::String)
            {
                const auto& path = *reinterpret_cast<const FString*>(data);
                return !path.IsEmpty() && to_lower_ascii(to_string(*path)) == m_target_info.full_path;
            }

            const auto& path = *reinterpret_cast<const FSoftObjectPath*>(data);
            if (path.IsNull())
            {
                return false;
            }
            if (m_target_info.soft_path_type == SoftPathType::TopLevelAssetPath)
            {
                const auto asset_path = path.GetAssetPath();
                if (asset_path.GetPackageName() != m_target_info.package_name || asset_path.GetAssetName() != m_target_info.asset_name)
                {
                    return false;
                }
            }
            else if (path.GetAssetPathName() != m_target_info.asset_path_name)
            {
                return false;
            }
            const auto sub_path = path.GetSubPathString();
            return to_lower_ascii(to_string(*sub_path)) == m_target_info.sub_path;
        }

        auto add_reference(ReferenceKind kind, std::string_view suffix = {}) -> void
        {
            if (m_object_name.empty())
            {
                m_object_name = to_string(m_object->GetFullName());
            }
            // The same reference is often in every element of an array, so only the first one is added.
            auto key = fmt::format("{} {}{}", reference_kind_to_string(kind), make_property_path(false), suffix);
            const auto [it, was_added] = m_object_references.try_emplace(std::move(key), m_references.size());
            if (!was_added)
            {
                ++m_references[it->second].num_more;
                return;
            }
            m_references.emplace_back(ObjectReference{
                    .object = TrackedObject{m_object},
                    .kind = kind,
                    .is_default_object = m_is_default_object,
                    .object_name = m_object_name,
                    .property_path = make_property_path(true).append(suffix),
            });
        }

        auto make_property_path(bool with_indexes) const -> std::string
        {
            std::string path{};
            for (const auto& part : m_path)
            {
                if (part.index >= 0)
                {
                    if (with_indexes)
                    {
                        path += fmt::format("[{}]", part.index);
                    }
                    continue;
                }
                if (!path.empty())
                {
                    path += '.';
                }
                path += part.property ? to_string(part.property->GetName()) : part.text;
                if (part.row_name != FName{})
                {
                    path += fmt::format("[{}]", to_string(part.row_name.ToString()));
                }
            }
            return path;
        }
    };

    ReferenceSearch::ReferenceSearch(UObject* target) : m_target(target), m_target_name(to_string(target->GetFullName()))
    {
    }

    ReferenceSearch::~ReferenceSearch() = default;

    auto ReferenceSearch::start(UObject* target) -> std::shared_ptr<ReferenceSearch>
    {
        auto search = std::make_shared<ReferenceSearch>(target);
        // The callback shares ownership, so the search can be let go of while the callback is running.
        const auto callback = [search](auto& data, auto&&...) {
            if (!search->tick())
            {
                data.RemoveSelf();
            }
        };
        const Hook::FCallbackOptions options{false, false, STR("UE4SS"), STR("ReferenceSearch")};
        const auto callback_id = UE4SSRuntime::IsEngineTickAvailable() ? Hook::RegisterEngineTickPostCallback(callback, options)
                                                                       : Hook::RegisterGameViewportClientTickPostCallback(callback, options);
        if (callback_id == Hook::ERROR_ID)
        {
            search->finish(State::Unavailable);
        }
        return search;
    }

    auto ReferenceSearch::cancel() -> void
    {
        finish(State::Cancelled);
    }

    auto ReferenceSearch::take_new_references(std::vector<ObjectReference>& out_references) -> bool
    {
        std::lock_guard lock{m_new_references_mutex};
        if (m_new_references.empty())
        {
            return false;
        }
        std::ranges::move(m_new_references, std::back_inserter(out_references));
        m_new_references.clear();
        return true;
    }

    auto ReferenceSearch::finish(State state) -> void
    {
        auto expected = State::Running;
        m_state.compare_exchange_strong(expected, state);
    }

    auto ReferenceSearch::tick() -> bool
    {
        if (m_state != State::Running)
        {
            return false;
        }
        try
        {
            search_slice();
        }
        catch (const std::exception& e)
        {
            UE4SS_ERROR_OUTPUTTER()
            finish(State::Failed);
        }
        return m_state == State::Running;
    }

    auto ReferenceSearch::search_slice() -> void
    {
        if (!m_target.is_alive())
        {
            finish(State::TargetDestroyed);
            return;
        }
        if (!m_target_info)
        {
            m_target_info = std::make_unique<const TargetInfo>(m_target.object);
        }

        const auto slice_end = std::chrono::steady_clock::now() + SliceDuration;
        const auto num_objects = FUObjectArray::GetNumElements();
        m_num_objects = num_objects;

        ReferenceScanner scanner{m_target, *m_target_info};
        int32_t index = m_num_objects_searched;
        while (index < num_objects && m_num_references_found + scanner.m_references.size() < MaxReferences)
        {
            try
            {
                scanner.scan_object(index);
            }
            catch (const std::exception&)
            {
                // Something about this object isn't supported in this engine version, so go on with the next one.
            }
            ++index;
            if (index % NumObjectsBetweenTimeChecks == 0 && std::chrono::steady_clock::now() >= slice_end)
            {
                break;
            }
        }
        m_num_objects_searched = index;
        m_num_references_found += scanner.m_references.size();

        if (!scanner.m_references.empty())
        {
            std::lock_guard lock{m_new_references_mutex};
            std::ranges::move(scanner.m_references, std::back_inserter(m_new_references));
        }
        if (m_num_references_found >= MaxReferences)
        {
            m_reached_limit = true;
            finish(State::Finished);
        }
        else if (index >= num_objects)
        {
            finish(State::Finished);
        }
    }
} // namespace RC
