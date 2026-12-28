// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>

#include "nightcap/darwin/foundation.h"

namespace nightcap::darwin {
namespace {

using Text = const unsigned char*;

template <typename F>
F host(const loader::HostLibrary& library, const char* name) {
    const auto address = library.find(name);
    return address ? reinterpret_cast<F>(*address) : nullptr;
}

Text text(const char* s) { return reinterpret_cast<Text>(s); }

TEST(DarwinLibxml2, ParsesEditsSavesAndRereadsThroughTheHostLibrary) {
    const loader::HostLibrary xml = make_libxml2();
    const auto read_doc = host<void* (*)(Text, const char*, const char*, int)>(xml, "_xmlReadDoc");
    const auto read_file = host<void* (*)(const char*, const char*, int)>(xml, "_xmlReadFile");
    const auto root_of = host<void* (*)(void*)>(xml, "_xmlDocGetRootElement");
    const auto get_prop = host<unsigned char* (*)(void*, Text)>(xml, "_xmlGetProp");
    const auto new_child = host<void* (*)(void*, void*, Text, Text)>(xml, "_xmlNewChild");
    const auto content = host<unsigned char* (*)(void*)>(xml, "_xmlNodeGetContent");
    const auto save = host<int (*)(const char*, void*, int)>(xml, "_xmlSaveFormatFile");
    const auto free_doc = host<void (*)(void*)>(xml, "_xmlFreeDoc");
    const auto xml_free = host<void (**)(void*)>(xml, "_xmlFree");
    ASSERT_NE(read_doc, nullptr);
    ASSERT_NE(xml_free, nullptr);

    void* doc = read_doc(text("<root a=\"1\"><child>text</child></root>"), nullptr, nullptr, 0);
    if (doc == nullptr) GTEST_SKIP() << "libxml2 is not installed";
    void* root = root_of(doc);
    ASSERT_NE(root, nullptr);
    unsigned char* prop = get_prop(root, text("a"));
    ASSERT_NE(prop, nullptr);
    EXPECT_STREQ(reinterpret_cast<char*>(prop), "1");
    (*xml_free)(prop);
    ASSERT_NE(new_child(root, nullptr, text("added"), text("value")), nullptr);

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("nightcap-libxml2-" + std::to_string(::getpid()) + ".xml");
    EXPECT_GT(save(path.c_str(), doc, 1), 0);
    free_doc(doc);

    constexpr int kNoBlanks = 1 << 8;  // XML_PARSE_NOBLANKS drops the indentation the formatted save added.
    void* reread = read_file(path.c_str(), nullptr, kNoBlanks);
    std::filesystem::remove(path);
    ASSERT_NE(reread, nullptr);
    unsigned char* all = content(root_of(reread));
    ASSERT_NE(all, nullptr);
    EXPECT_STREQ(reinterpret_cast<char*>(all), "textvalue");
    (*xml_free)(all);
    free_doc(reread);
}

}  // namespace
}  // namespace nightcap::darwin
