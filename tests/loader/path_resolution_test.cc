// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "loader/path_resolution.h"

#include <gtest/gtest.h>

namespace nightcap::loader::detail {
namespace {

using std::filesystem::path;

PathRoots roots(std::optional<path> system_root = std::nullopt) {
    return PathRoots{"/app/Contents/MacOS", "/app/Contents/Frameworks/A.framework", system_root};
}

std::optional<path> resolved(std::string_view text, const PathRoots& r) {
    auto found = resolve_path(text, r);
    if (!found) return std::nullopt;
    return found->path;
}

std::vector<path> paths(const std::vector<SearchPath>& found) {
    std::vector<path> out;
    for (const SearchPath& p : found) out.push_back(p.path);
    return out;
}

TEST(PathResolution, ExpandsExecutableAndLoaderPath) {
    EXPECT_EQ(resolved("@executable_path/libmimalloc.3.dylib", roots()),
              path("/app/Contents/MacOS/libmimalloc.3.dylib"));
    EXPECT_EQ(resolved("@loader_path/../B.framework/B", roots()), path("/app/Contents/Frameworks/B.framework/B"));
    EXPECT_EQ(resolved("@loader_path/./tree", roots()), path("/app/Contents/Frameworks/A.framework/tree"));
    EXPECT_EQ(resolved("@executable_path", roots()), path("/app/Contents/MacOS"));
    EXPECT_FALSE(resolve_path("@executable_path/x", roots())->in_system_root);
}

TEST(PathResolution, MapsAbsolutePathsOnlyUnderSystemRoot) {
    EXPECT_FALSE(resolve_path("/usr/lib/libc++.1.dylib", roots()));
    const auto found = resolve_path("/usr/lib/libc++.1.dylib", roots(path("/opt/darwin")));
    ASSERT_TRUE(found);
    EXPECT_EQ(found->path, path("/opt/darwin/usr/lib/libc++.1.dylib"));
    EXPECT_TRUE(found->in_system_root);
    EXPECT_FALSE(resolve_path("/usr/../../etc/passwd", roots(path("/opt/darwin"))));
}

TEST(PathResolution, RejectsRelativeAndUnknownTokens) {
    EXPECT_FALSE(resolve_path("libfoo.dylib", roots()));
    EXPECT_FALSE(resolve_path("@rpath/libfoo.dylib", roots()));
    EXPECT_FALSE(resolve_path("@executable_pathX/libfoo.dylib", roots()));
    EXPECT_FALSE(resolve_path("", roots()));
}

TEST(PathResolution, SearchesRpathsInOrder) {
    const std::vector<SearchPath> rpaths = {{"/app/Contents/MacOS/tree"}, {"/app/Contents/MacOS"}};
    EXPECT_EQ(
        paths(candidate_paths("@rpath/libmimalloc.3.dylib", roots(), rpaths)),
        (std::vector<path>{"/app/Contents/MacOS/tree/libmimalloc.3.dylib", "/app/Contents/MacOS/libmimalloc.3.dylib"}));
    EXPECT_TRUE(candidate_paths("@rpath/libmimalloc.3.dylib", roots(), {}).empty());
}

TEST(PathResolution, NonRpathNamesHaveOneCandidate) {
    EXPECT_EQ(paths(candidate_paths("@executable_path/x.dylib", roots(), {{"/ignored"}})),
              (std::vector<path>{"/app/Contents/MacOS/x.dylib"}));
    EXPECT_TRUE(candidate_paths("/usr/lib/libSystem.B.dylib", roots(), {}).empty());
}

TEST(PathResolution, AppRpathDotDotResolvesLexically) {
    EXPECT_EQ(paths(candidate_paths("@rpath/../x.dylib", roots(), {{"/app/Contents/MacOS"}})),
              (std::vector<path>{"/app/Contents/x.dylib"}));
}

TEST(PathResolution, SystemRootRpathCannotEscapeTheRoot) {
    const PathRoots r = roots(path("/opt/darwin"));
    const std::vector<SearchPath> rpaths = {{"/opt/darwin/usr/lib", true}};
    EXPECT_TRUE(candidate_paths("@rpath/../../../lib/x.dylib", r, rpaths).empty());
    const std::vector<SearchPath> inside = candidate_paths("@rpath/../local/x.dylib", r, rpaths);
    ASSERT_EQ(inside.size(), 1u);
    EXPECT_EQ(inside[0].path, path("/opt/darwin/usr/local/x.dylib"));
    EXPECT_TRUE(inside[0].in_system_root);
}

TEST(PathResolution, IsWithin) {
    EXPECT_TRUE(is_within("/opt/darwin/usr/lib/x", "/opt/darwin"));
    EXPECT_TRUE(is_within("/opt/darwin", "/opt/darwin"));
    EXPECT_FALSE(is_within("/opt/darwinX/lib", "/opt/darwin"));
    EXPECT_FALSE(is_within("/opt/lib", "/opt/darwin"));
}

}  // namespace
}  // namespace nightcap::loader::detail
