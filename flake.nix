{
  description = "Runs Roblox's macOS client on Linux";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      recipe = ./packaging/nix/nightcap.nix;
      # Unset for a tree with uncommitted changes, as the log header then cannot name one commit.
      gitCommit = if self ? rev then builtins.substring 0 12 self.rev else "";
      # The latest release's AppImage; installs without compiling.
      nightcap-mac = pkgs.callPackage ./packaging/nix/nightcap-bin.nix { };
      nightcap-mac-src = pkgs.callPackage recipe { inherit gitCommit; };
    in
    {
      packages.${system} = {
        default = nightcap-mac;
        inherit nightcap-mac nightcap-mac-src;
      };

      apps.${system}.default = {
        type = "app";
        program = "${nightcap-mac}/bin/nightcap";
        meta.description = nightcap-mac.meta.description;
      };

      overlays.default = final: _prev: {
        nightcap-mac = final.callPackage ./packaging/nix/nightcap-bin.nix { };
        nightcap-mac-src = final.callPackage recipe { inherit gitCommit; };
      };

      devShells.${system}.default = pkgs.mkShell {
        inputsFrom = [ nightcap-mac-src ];
        packages = [
          pkgs.llvmPackages_22.clang-tools
          pkgs.gdb
        ];
        shellHook = ''
          export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:${pkgs.lib.makeLibraryPath nightcap-mac-src.buildInputs}"
        '';
      };
    };
}
