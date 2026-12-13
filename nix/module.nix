# NixOS module for Cyber Nexus.
{ self }:
{ config, lib, pkgs, ... }:

let
  cfg = config.programs.cyber-nexus;
in
{
  options.programs.cyber-nexus = {
    enable = lib.mkEnableOption "Cyber Nexus Cyberpunk 2077 mod manager";

    package = lib.mkOption {
      type = lib.types.package;
      default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      defaultText = lib.literalExpression
        "self.packages.\${pkgs.stdenv.hostPlatform.system}.default";
      description = "The Cyber Nexus package to install.";
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [ cfg.package ];

    # Make Nexus "Mod manager download" links open Cyber Nexus.
    xdg.mime.defaultApplications."x-scheme-handler/nxm" =
      [ "io.github._0pl1v10n.CyberNexus.desktop" ];
  };
}
