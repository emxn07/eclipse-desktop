{
  description = "Eclipse: a fast, native C++ desktop shell for Hyprland";

  # Eclipse builds against whatever nixpkgs you already use: in your own flake, write
  #   eclipse-desktop.inputs.nixpkgs.follows = "nixpkgs";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});

      # the version in shell/CMakeLists.txt, plus the commit between releases
      cmakeVersion = builtins.head (builtins.match ".*project\\(eclipse VERSION ([0-9.]+).*"
        (builtins.readFile ./shell/CMakeLists.txt));
      version = cmakeVersion + nixpkgs.lib.optionalString (self ? shortRev) "+${self.shortRev}";
    in
    {
      packages = forAll (pkgs: rec {
        eclipse-desktop = pkgs.callPackage ./nix/package.nix { src = self; inherit version; };
        default = eclipse-desktop;
      });

      overlays.default = final: prev: {
        eclipse-desktop = final.callPackage ./nix/package.nix { src = self; inherit version; };
      };

      nixosModules.default = import ./nix/module.nix self;
      nixosModules.eclipse-desktop = self.nixosModules.default;

      # `nix develop` in a clone: cmake, the compiler and every library, for working on Eclipse
      devShells = forAll (pkgs: {
        default = pkgs.mkShell { inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.default ]; };
      });

      # `nix flake check`: the package builds and the module evaluates in a small system
      checks = forAll (pkgs: {
        package = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
        module = (nixpkgs.lib.nixosSystem {
          inherit (pkgs.stdenv.hostPlatform) system;
          modules = [
            self.nixosModules.default
            {
              programs.eclipse-desktop.enable = true;
              boot.loader.grub.enable = false;
              fileSystems."/" = { device = "/dev/null"; fsType = "ext4"; };
              system.stateVersion = "26.11";
            }
          ];
        }).config.system.build.toplevel;
      });
    };
}
