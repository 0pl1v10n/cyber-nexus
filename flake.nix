{
  description = "Cyber Nexus — curated Cyberpunk 2077 mod pack manager";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};

      cyber-nexus = pkgs.stdenv.mkDerivation {
        pname = "cyber-nexus";
        version = "0.1.3";
        src = self;

        nativeBuildInputs = with pkgs; [
          meson
          ninja
          pkg-config
          wrapGAppsHook3
        ];

        buildInputs = with pkgs; [
          gtk3
          glib
          json-glib
          libsoup_3
          libarchive
          libsecret
          sqlite
          hicolor-icon-theme
        ];

        mesonFlags = [
          "-Dgithub_repo=0pl1v10n/cyber-nexus"
        ];

        doCheck = false;

        meta = with pkgs.lib; {
          description = "Curated Cyberpunk 2077 mod pack manager";
          homepage = "https://github.com/0pl1v10n/cyber-nexus";
          license = licenses.gpl3Plus;
          mainProgram = "cyber-nexus";
          platforms = platforms.linux;
        };
      };
    in
    {
      packages.${system} = {
        default = cyber-nexus;
        cyber-nexus = cyber-nexus;
      };

      overlays.default = final: prev: {
        cyber-nexus = cyber-nexus;
      };

      nixosModules.default = import ./nix/module.nix { inherit self; };
    };
}
