// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CoreML's value classes, and Contacts. There is no Core ML runtime to execute a
// compiled .mlmodelc, so loading a model fails with an error the client logs;
// multi-arrays and feature values are real because the client builds them itself.

#include "fnd.h"

namespace nightcap::darwin {

void* block_copy(const void* raw);
void block_release(const void* raw);

namespace fnd {
namespace {

Id error_of(const char* domain, std::int64_t code, const char* text) {
    Id info = dictionary_from({{constant_string("NSLocalizedDescription"), constant_string(text)}});
    return msg(as_id(objc::class_named("NSError")), "errorWithDomain:code:userInfo:", constant_string(domain), code,
               info);
}

Id model_unavailable(Id* error) {
    if (error != nullptr)
        *error = error_of("com.apple.CoreML", 0, "Core ML models cannot run here: Nightcap has no Core ML runtime.");
    return nullptr;
}
Id model_load(Id, Sel, Id, Id* error) { return model_unavailable(error); }
Id model_load_configured(Id, Sel, Id, Id, Id* error) { return model_unavailable(error); }

// The compute-units value sits in the ivar itself.
std::int64_t compute_units(Id self, Sel) { return reinterpret_cast<std::int64_t>(state_slot(self)); }
void set_compute_units(Id self, Sel, std::int64_t units) { state_slot(self) = reinterpret_cast<void*>(units); }

struct MultiArray {
    void* data = nullptr;
    Id shape = nullptr, strides = nullptr;
    std::int64_t type = 0;
    void* deallocator = nullptr;
};

Class g_multi_array, g_feature_value;

Id multi_init(Id self, Sel, void* data, Id shape, Id strides, std::int64_t type, const void* deallocator, Id* error) {
    if (error != nullptr) *error = nullptr;
    auto* array = new MultiArray;
    array->data = data;
    array->shape = shape != nullptr ? msg(shape, "copy") : nullptr;
    array->strides = strides != nullptr ? msg(strides, "copy") : nullptr;
    array->type = type;
    array->deallocator = deallocator != nullptr ? block_copy(deallocator) : nullptr;
    state_slot(self) = array;
    return self;
}
void multi_dealloc(Id self, Sel) {
    if (auto* array = state<MultiArray>(self)) {
        if (array->deallocator != nullptr) {
            call_block<void, void*>(array->deallocator, array->data);
            block_release(array->deallocator);
        }
        for (Id held : {array->shape, array->strides}) {
            if (held != nullptr) objc::release(held);
        }
        delete array;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
void* multi_data(Id self, Sel) { return state<MultiArray>(self) != nullptr ? state<MultiArray>(self)->data : nullptr; }
Id multi_shape(Id self, Sel) { return state<MultiArray>(self) != nullptr ? state<MultiArray>(self)->shape : nullptr; }
Id multi_strides(Id self, Sel) {
    return state<MultiArray>(self) != nullptr ? state<MultiArray>(self)->strides : nullptr;
}
std::int64_t multi_type(Id self, Sel) { return state<MultiArray>(self) != nullptr ? state<MultiArray>(self)->type : 0; }
std::int64_t multi_count(Id self, Sel) {
    const MultiArray* array = state<MultiArray>(self);
    const std::vector<Id>* shape = array != nullptr ? array_items(array->shape) : nullptr;
    if (shape == nullptr) return 0;
    std::int64_t count = 1;
    for (Id extent : *shape) count *= msg<std::int64_t>(extent, "longLongValue");
    return count;
}

constexpr std::int64_t kFeatureImage = 4, kFeatureMultiArray = 5;

struct FeatureValue {
    std::int64_t type = 0;
    Id value = nullptr;
};

[[gnu::always_inline]] inline Id feature_new(std::int64_t type, Id value) {
    Id object = make_instance(g_feature_value);
    state_slot(object) = new FeatureValue{type, value != nullptr ? objc::retain(value) : nullptr};
    return keep(object);
}
Id feature_with_array(Id, Sel, Id array) { return feature_new(kFeatureMultiArray, array); }
Id feature_with_image(Id, Sel, Id image) { return feature_new(kFeatureImage, image); }
void feature_dealloc(Id self, Sel) {
    if (auto* feature = state<FeatureValue>(self)) {
        if (feature->value != nullptr) objc::release(feature->value);
        delete feature;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
std::int64_t feature_type(Id self, Sel) {
    return state<FeatureValue>(self) != nullptr ? state<FeatureValue>(self)->type : 0;
}
Id feature_array(Id self, Sel) {
    const FeatureValue* feature = state<FeatureValue>(self);
    return feature != nullptr && feature->type == kFeatureMultiArray ? feature->value : nullptr;
}
Id feature_image(Id self, Sel) {
    const FeatureValue* feature = state<FeatureValue>(self);
    return feature != nullptr && feature->type == kFeatureImage ? feature->value : nullptr;
}

// ---- Contacts. Linux has no system address book, so access reads as denied and nothing is asked of the user,
// which is also what Nightcap 0.x answered for contacts.

constexpr std::int64_t kContactsDenied = 2;

Id contacts_error() { return error_of("CNErrorDomain", 100, "Access to contacts is not available."); }
std::int64_t contacts_status(Id, Sel, std::int64_t) { return kContactsDenied; }
void contacts_request(Id, Sel, std::int64_t, const void* handler) {
    if (handler != nullptr) call_block<void, signed char, Id>(handler, 0, contacts_error());
}
// NO always comes with an error: the client puts the error's fields in a dictionary.
signed char contacts_enumerate(Id, Sel, Id, Id* error, const void*) {
    if (error != nullptr) *error = contacts_error();
    return 0;
}

Id fetch_init(Id self, Sel, Id keys) {
    state_slot(self) = keys != nullptr ? msg(keys, "copy") : nullptr;
    return self;
}
Id fetch_keys(Id self, Sel) { return state<objc::Object>(self); }
void fetch_dealloc(Id self, Sel) {
    if (Id keys = state<objc::Object>(self)) objc::release(keys);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

}

void define_coreml() {
    Builder("MLModel", &objc::g_nsobject_class)
        .cmethod("modelWithContentsOfURL:error:", model_load)
        .cmethod("modelWithContentsOfURL:configuration:error:", model_load_configured)
        .finish();
    Builder("MLPredictionOptions", &objc::g_nsobject_class).finish();
    Builder("MLModelConfiguration", &objc::g_nsobject_class)
        .ivar("_impl")
        .method("computeUnits", compute_units)
        .method("setComputeUnits:", set_compute_units)
        .finish();
    g_multi_array = Builder("MLMultiArray", &objc::g_nsobject_class)
                        .ivar("_impl")
                        .method("initWithDataPointer:shape:dataType:strides:deallocator:error:", multi_init)
                        .method("dealloc", multi_dealloc)
                        .method("dataPointer", multi_data)
                        .method("shape", multi_shape)
                        .method("strides", multi_strides)
                        .method("dataType", multi_type)
                        .method("count", multi_count)
                        .finish();
    g_feature_value = Builder("MLFeatureValue", &objc::g_nsobject_class)
                          .ivar("_impl")
                          .cmethod("featureValueWithMultiArray:", feature_with_array)
                          .cmethod("featureValueWithPixelBuffer:", feature_with_image)
                          .method("dealloc", feature_dealloc)
                          .method("type", feature_type)
                          .method("multiArrayValue", feature_array)
                          .method("imageBufferValue", feature_image)
                          .finish();

    Builder("CNContactStore", &objc::g_nsobject_class)
        .cmethod("authorizationStatusForEntityType:", contacts_status)
        .method("requestAccessForEntityType:completionHandler:", contacts_request)
        .method("enumerateContactsWithFetchRequest:error:usingBlock:", contacts_enumerate)
        .finish();
    Builder("CNContactFetchRequest", &objc::g_nsobject_class)
        .ivar("_impl")
        .method("initWithKeysToFetch:", fetch_init)
        .method("keysToFetch", fetch_keys)
        .method("dealloc", fetch_dealloc)
        .finish();
}

}  // namespace fnd
}  // namespace nightcap::darwin
