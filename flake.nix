{
  description = "seagrass — minimal work-breaks / late-night-reminder tray app";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
  inputs.systems.url = "github:nix-systems/default";
  inputs.flake-utils = {
    url = "github:numtide/flake-utils";
    inputs.systems.follows = "systems";
  };

  outputs =
    { nixpkgs, flake-utils, ... }:
    flake-utils.lib.eachDefaultSystem (
      system:
      let
        pkgs = nixpkgs.legacyPackages.${system};
      in
      {
        devShells.default = pkgs.mkShell {
          packages = with pkgs; [
            gcc
            gdb
            pkg-config

            # windowing / GPU for ImGui (GLFW + OpenGL)
            glfw
            glew
            mesa # libGL / GL headers

            # system tray (zserge/tray uses GTK + appindicator on Linux)
            gtk3
            libappindicator-gtk3

            # desktop notifications
            libnotify

            # misc build/format tooling
            clang-tools
            nixfmt
          ];

          shellHook = ''
            echo "seagrass devShell ready — run 'make' to build."
          '';
        };
      }
    );
}
