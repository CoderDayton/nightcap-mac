{
  description = "Runs Roblox's macOS client on Linux";

  inputs = {
    flake-parts.url = "github:hercules-ci/flake-parts";
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs =
    inputs@{ flake-parts, ... }:
    flake-parts.lib.mkFlake { inherit inputs; } {
      systems = [ "x86_64-linux" ];
      perSystem =
        { pkgs, ... }:
        let
          package = pkgs.callPackage ./packaging/nix/package.nix { };
        in
        {
          packages.default = package;
          devShells.default = pkgs.mkShell {
            inputsFrom = [ package ];
            nativeBuildInputs = with pkgs; [
              llvmPackages_22.clang-tools
              gdb
            ];
            shellHook = ''
              export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:${pkgs.lib.makeLibraryPath package.buildInputs}"
            '';
          };
        };
    };
}
