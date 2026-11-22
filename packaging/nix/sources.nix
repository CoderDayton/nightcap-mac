# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
{ fetchurl }:
let
  release = repo: version: sha256: rec {
    tag = "${repo}-${version}";
    archive = fetchurl {
      url = "https://github.com/apple-oss-distributions/${repo}/archive/refs/tags/${tag}.tar.gz";
      inherit sha256;
    };
  };
in
{
  llvm = fetchurl {
    url = "https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.4/llvm-project-23.1.4.src.tar.xz";
    sha256 = "819ecf7351f1a66f76b2d701d8942faaf5faeb324cb90c9d5b090de142434bb2";
  };

  apple = [
    (release "xnu" "12377.121.6" "3898466e5f4ba16c6e2ea291987e097792349a0b34dda89191c4b5e8da29118c")
    (release "Libc" "1752.120.2" "b7b6c6d185ef59187c392824ef464a0ebdb6b962d1574abbb93d3aa15e20d826")
    (release "libpthread" "539.100.4" "c815492b81044b1cf8d53b124a9ac9503697439e96325daac982adad934d7cd4")
    (release "Libinfo" "600" "ea37be1f7876e8ca20761ab03f484f1cb0fa1ac15c437bb5615167c88529563b")
    (release "dyld" "1378" "509c8b081153a7b9ff08d6ddf0a681c0ab5190e1e336ef2e9748b801bdb9c59e")
    (release "libplatform" "375.120.2" "c0962595da8899cf54445698fd71bddc2118edb8ce8e3d6e11a29ef96ad754bc")
    (release "libmalloc" "812.100.31" "a2966b7790c9dc7b66af22160070b9f7faa9aceb8eb1f89b36cbeb82811d5fff")
  ];
}
