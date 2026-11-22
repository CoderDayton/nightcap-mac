{
  description = "Runs Roblox's macOS client on Linux";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { nixpkgs, ... }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      nightcap = pkgs.callPackage ./packaging/nix/nightcap.nix { };
    in
    {
      packages.${system}.default = nightcap;

      devShells.${system}.default = pkgs.mkShell {
        inputsFrom = [ nightcap ];
        packages = [
          pkgs.llvmPackages_22.clang-tools
          pkgs.gdb
        ];
        shellHook = ''
          export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:${pkgs.lib.makeLibraryPath nightcap.buildInputs}"
        '';
      };
    };
}
