{
  description = "NCPD — curated Cyberpunk 2077 mod pack manager";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};

      ncpd = pkgs.stdenv.mkDerivation {
        pname = "ncpd";
        version = "0.2.1";
        src = self;

        nativeBuildInputs = with pkgs; [
          meson
          ninja
          pkg-config
          wrapGAppsHook3
          desktop-file-utils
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
          "-Dgithub_repo=0pl1v10n/ncpd"
        ];

        doCheck = false;

        meta = with pkgs.lib; {
          description = "Curated Cyberpunk 2077 mod pack manager";
          homepage = "https://github.com/0pl1v10n/ncpd";
          license = licenses.gpl3Plus;
          mainProgram = "ncpd";
          platforms = platforms.linux;
        };
      };
    in
    {
      packages.${system} = {
        default = ncpd;
        ncpd = ncpd;
      };

      overlays.default = final: prev: {
        ncpd = ncpd;
      };

      nixosModules.default = import ./nix/module.nix { inherit self; };
    };
}
