# NixOS module for NCPD.
{ self }:
{ config, lib, pkgs, ... }:

let
  cfg = config.programs.ncpd;
in
{
  options.programs.ncpd = {
    enable = lib.mkEnableOption "NCPD Cyberpunk 2077 mod manager";

    package = lib.mkOption {
      type = lib.types.package;
      default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      defaultText = lib.literalExpression
        "self.packages.\${pkgs.stdenv.hostPlatform.system}.default";
      description = "The NCPD package to install.";
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [ cfg.package ];

    # Make Nexus "Mod manager download" links open NCPD.
    xdg.mime.defaultApplications."x-scheme-handler/nxm" =
      [ "io.github._0pl1v10n.NCPD.desktop" ];
  };
}
