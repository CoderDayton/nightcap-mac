// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <string>

#include "fnd.h"
#include "nightcap/darwin/foundation.h"

namespace nightcap::darwin {

namespace {
NotificationHandler g_notification_handler = nullptr;
}

void set_notification_handler(NotificationHandler handler) { g_notification_handler = handler; }

namespace fnd {
namespace {

constexpr std::int64_t kStatusDenied = 1, kStatusAuthorized = 2;

std::int64_t authorization() { return g_notification_handler != nullptr ? kStatusAuthorized : kStatusDenied; }

Class g_center, g_settings, g_content, g_request, g_attachment, g_action, g_category;

struct Content {
    Id title = nullptr, body = nullptr, category = nullptr, attachments = nullptr;
};

void hold(Id* slot, Id value) {
    if (value != nullptr) value = msg(value, "copy");
    if (*slot != nullptr) objc::release(*slot);
    *slot = value;
}

Content& content_of(Id self) {
    if (state_slot(self) == nullptr) state_slot(self) = new Content;
    return *state<Content>(self);
}
Id content_title(Id self, Sel) { return content_of(self).title; }
Id content_body(Id self, Sel) { return content_of(self).body; }
Id content_category(Id self, Sel) { return content_of(self).category; }
Id content_attachments(Id self, Sel) { return content_of(self).attachments; }
void content_set_title(Id self, Sel, Id value) { hold(&content_of(self).title, value); }
void content_set_body(Id self, Sel, Id value) { hold(&content_of(self).body, value); }
void content_set_category(Id self, Sel, Id value) { hold(&content_of(self).category, value); }
void content_set_attachments(Id self, Sel, Id value) { hold(&content_of(self).attachments, value); }
void content_dealloc(Id self, Sel) {
    if (auto* content = state<Content>(self)) {
        for (Id held : {content->title, content->body, content->category, content->attachments}) {
            if (held != nullptr) objc::release(held);
        }
        delete content;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

struct Request {
    Id identifier = nullptr, content = nullptr;
};

Id request_new(Id, Sel, Id identifier, Id content, Id) {
    Id object = make_instance(g_request);
    auto* request = new Request;
    hold(&request->identifier, identifier);
    request->content = content != nullptr ? objc::retain(content) : nullptr;
    state_slot(object) = request;
    return keep(object);
}
Id request_identifier(Id self, Sel) {
    return state<Request>(self) != nullptr ? state<Request>(self)->identifier : nullptr;
}
Id request_content(Id self, Sel) { return state<Request>(self) != nullptr ? state<Request>(self)->content : nullptr; }
void request_dealloc(Id self, Sel) {
    if (auto* request = state<Request>(self)) {
        for (Id held : {request->identifier, request->content}) {
            if (held != nullptr) objc::release(held);
        }
        delete request;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id attachment_new(Id, Sel, Id, Id, Id, Id* error) {
    if (error != nullptr) *error = nullptr;
    return keep(make_instance(g_attachment));
}
Id action_new(Id, Sel, Id, Id, std::uint64_t) { return keep(make_instance(g_action)); }
Id category_new(Id, Sel, Id, Id, Id, std::uint64_t) { return keep(make_instance(g_category)); }

std::int64_t settings_status(Id, Sel) { return authorization(); }

Id center_current(Id, Sel) {
    static Id center = make_instance(g_center);
    return center;
}
void center_set_delegate(Id self, Sel, Id delegate) { state_slot(self) = delegate; }
Id center_delegate(Id self, Sel) { return state<objc::Object>(self); }
void center_request(Id, Sel, std::uint64_t, const void* handler) {
    if (handler != nullptr) call_block<void, signed char, Id>(handler, authorization() == kStatusAuthorized, nullptr);
}
void center_settings(Id, Sel, const void* handler) {
    if (handler == nullptr) return;
    Id settings = make_instance(g_settings);
    call_block<void, Id>(handler, settings);
    objc::release(settings);
}
void center_ignore(Id, Sel, Id) {}
void center_add(Id, Sel, Id request, const void* handler) {
    Id content = request != nullptr ? msg(request, "content") : nullptr;
    if (g_notification_handler != nullptr && content != nullptr) {
        Id title = msg(content, "title");
        Id body = msg(content, "body");
        g_notification_handler(title != nullptr ? utf8_of(title) : std::string(),
                               body != nullptr ? utf8_of(body) : std::string());
    }
    if (handler != nullptr) call_block<void, Id>(handler, nullptr);
}

// NSUserNotification, the older API, goes to the same handler.
enum UserField { kTitle, kSubtitle, kInformativeText, kIdentifier, kUserInfo, kSoundName, kContentImage, kUserFields };
struct UserNotification {
    Id fields[kUserFields] = {};
};
UserNotification& user_of(Id self) {
    if (state_slot(self) == nullptr) state_slot(self) = new UserNotification;
    return *state<UserNotification>(self);
}
template <UserField F>
Id user_get(Id self, Sel) {
    return user_of(self).fields[F];
}
template <UserField F>
void user_set(Id self, Sel, Id value) {
    hold(&user_of(self).fields[F], value);
}
void user_dealloc(Id self, Sel) {
    if (auto* user = state<UserNotification>(self)) {
        for (Id held : user->fields) {
            if (held != nullptr) objc::release(held);
        }
        delete user;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

Id g_user_delegate = nullptr;
Id user_center_default(Id, Sel) {
    static Id center = make_instance(objc::class_named("NSUserNotificationCenter"));
    return center;
}
void user_center_set_delegate(Id, Sel, Id delegate) { g_user_delegate = delegate; }
Id user_center_delegate(Id, Sel) { return g_user_delegate; }
void user_center_deliver(Id, Sel, Id notification) {
    if (g_notification_handler == nullptr || notification == nullptr) return;
    Id title = user_of(notification).fields[kTitle];
    Id text = user_of(notification).fields[kInformativeText];
    g_notification_handler(title != nullptr ? utf8_of(title) : std::string(),
                           text != nullptr ? utf8_of(text) : std::string());
}
// Delivered notifications belong to the desktop once shown, so none are listed.
Id user_center_delivered(Id, Sel) { return keep(new_array({})); }
void user_center_remove_all(Id, Sel) {}

}

void define_notifications() {
    g_center = Builder("UNUserNotificationCenter", &objc::g_nsobject_class)
                   .ivar("_impl")
                   .cmethod("currentNotificationCenter", center_current)
                   .method("setDelegate:", center_set_delegate)
                   .method("delegate", center_delegate)
                   .method("requestAuthorizationWithOptions:completionHandler:", center_request)
                   .method("getNotificationSettingsWithCompletionHandler:", center_settings)
                   .method("setNotificationCategories:", center_ignore)
                   .method("removeDeliveredNotificationsWithIdentifiers:", center_ignore)
                   .method("removePendingNotificationRequestsWithIdentifiers:", center_ignore)
                   .method("addNotificationRequest:withCompletionHandler:", center_add)
                   .finish();
    g_settings = Builder("UNNotificationSettings", &objc::g_nsobject_class)
                     .method("authorizationStatus", settings_status)
                     .finish();
    Class content = Builder("UNNotificationContent", &objc::g_nsobject_class)
                        .ivar("_impl")
                        .method("title", content_title)
                        .method("body", content_body)
                        .method("categoryIdentifier", content_category)
                        .method("attachments", content_attachments)
                        .method("dealloc", content_dealloc)
                        .finish();
    g_content = Builder("UNMutableNotificationContent", content)
                    .method("setTitle:", content_set_title)
                    .method("setBody:", content_set_body)
                    .method("setCategoryIdentifier:", content_set_category)
                    .method("setAttachments:", content_set_attachments)
                    .finish();
    g_request = Builder("UNNotificationRequest", &objc::g_nsobject_class)
                    .ivar("_impl")
                    .cmethod("requestWithIdentifier:content:trigger:", request_new)
                    .method("identifier", request_identifier)
                    .method("content", request_content)
                    .method("dealloc", request_dealloc)
                    .finish();
    g_attachment = Builder("UNNotificationAttachment", &objc::g_nsobject_class)
                       .cmethod("attachmentWithIdentifier:URL:options:error:", attachment_new)
                       .finish();
    g_action = Builder("UNNotificationAction", &objc::g_nsobject_class)
                   .cmethod("actionWithIdentifier:title:options:", action_new)
                   .finish();
    g_category = Builder("UNNotificationCategory", &objc::g_nsobject_class)
                     .cmethod("categoryWithIdentifier:actions:intentIdentifiers:options:", category_new)
                     .finish();
    Builder("NSUserNotification", &objc::g_nsobject_class)
        .ivar("_impl")
        .method("title", user_get<kTitle>)
        .method("setTitle:", user_set<kTitle>)
        .method("subtitle", user_get<kSubtitle>)
        .method("setSubtitle:", user_set<kSubtitle>)
        .method("informativeText", user_get<kInformativeText>)
        .method("setInformativeText:", user_set<kInformativeText>)
        .method("identifier", user_get<kIdentifier>)
        .method("setIdentifier:", user_set<kIdentifier>)
        .method("userInfo", user_get<kUserInfo>)
        .method("setUserInfo:", user_set<kUserInfo>)
        .method("soundName", user_get<kSoundName>)
        .method("setSoundName:", user_set<kSoundName>)
        .method("contentImage", user_get<kContentImage>)
        .method("setContentImage:", user_set<kContentImage>)
        .method("dealloc", user_dealloc)
        .finish();
    Builder("NSUserNotificationCenter", &objc::g_nsobject_class)
        .cmethod("defaultUserNotificationCenter", user_center_default)
        .method("setDelegate:", user_center_set_delegate)
        .method("delegate", user_center_delegate)
        .method("deliverNotification:", user_center_deliver)
        .method("deliveredNotifications", user_center_delivered)
        .method("removeAllDeliveredNotifications", user_center_remove_all)
        .method("removeDeliveredNotification:", center_ignore)
        .finish();
}

}
}
