# NixOS module: `programs.eclipse-desktop.enable = true;` gives you Hyprland, the Eclipse
# programs, everything the bar and panels call, and the system setup they need (PAM for the
# lock screen, portals, polkit, keyring, fonts). Then, as your own user, run `eclipse-setup`
# once: it copies the Hyprland config to ~/.config/hypr.eclipse and switches to it.
self:
{ config, lib, pkgs, ... }:

let
  cfg = config.programs.eclipse-desktop;
in
{
  options.programs.eclipse-desktop = {
    enable = lib.mkEnableOption "the Eclipse desktop shell for Hyprland";

    package = lib.mkOption {
      type = lib.types.package;
      default = self.packages.${pkgs.stdenv.hostPlatform.system}.eclipse-desktop;
      defaultText = lib.literalExpression "eclipse-desktop.packages.\${system}.eclipse-desktop";
      description = "The Eclipse package to use.";
    };

    extraPackages = lib.mkOption {
      type = lib.types.listOf lib.types.package;
      default = with pkgs; [
        foot fuzzel                                     # terminal, dmenu fallback
        grim slurp swappy wl-clipboard cliphist wf-recorder hyprpicker   # screenshots, clipboard, recording
        libnotify brightnessctl playerctl wireplumber pavucontrol hyprsunset   # keys and panels
        btop networkmanagerapplet blueman jq            # system panel, nmtui/nm-connection-editor, the agent
        polkit_gnome adw-gtk3 sound-theme-freedesktop unicode-emoji
        hicolor-icon-theme adwaita-icon-theme
      ];
      defaultText = lib.literalMD "the programs `install.sh` installs on Arch";
      description = "Programs the bar, panels and key bindings call. Set to [ ] to choose them yourself.";
    };

    usrPaths = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = ''
        Eclipse and its Hyprland config name a few files under /usr (sounds, emoji list,
        adw-gtk3, cursor themes, the polkit agent). Link exactly those paths to the Nix
        packages with systemd-tmpfiles. Nothing else under /usr is created.
      '';
    };
  };

  config = lib.mkIf cfg.enable {
    programs.hyprland.enable = lib.mkDefault true; # Eclipse's config needs Hyprland 0.55+ (Lua)

    environment.systemPackages = [ cfg.package ] ++ cfg.extraPackages;

    # eclipse-lock checks your password through PAM, like /etc/pam.d/eclipse-lock on Arch.
    security.pam.services.eclipse-lock = { };
    security.polkit.enable = true;
    services.gnome.gnome-keyring.enable = lib.mkDefault true;
    programs.dconf.enable = true; # gsettings: cursor and GTK theme (theme_apps)

    xdg.portal = {
      enable = true;
      extraPortals = [ pkgs.xdg-desktop-portal-gtk ]; # file pickers; Hyprland's portal does screens
      config.hyprland.default = lib.mkDefault [ "hyprland" "gtk" ];
    };

    # What the panels talk to: Wi-Fi, Bluetooth, power modes, battery, drives.
    networking.networkmanager.enable = lib.mkDefault true;
    hardware.bluetooth.enable = lib.mkDefault true;
    services.blueman.enable = lib.mkDefault true;
    services.power-profiles-daemon.enable = lib.mkDefault (!config.services.tlp.enable);
    services.upower.enable = true;
    services.udisks2.enable = lib.mkDefault true;
    services.pipewire = {
      enable = lib.mkDefault true;
      pulse.enable = lib.mkDefault true;
      wireplumber.enable = lib.mkDefault true;
    };

    fonts.packages = with pkgs; [
      adwaita-fonts            # "Adwaita Mono", Eclipse's font
      nerd-fonts.jetbrains-mono  # the icons
      noto-fonts-color-emoji
    ];

    # Without it hicolor (every GTK app's fallback theme) has no icon-theme.cache.
    gtk.iconCache.enable = lib.mkDefault true;

    systemd.tmpfiles.rules = lib.mkIf cfg.usrPaths [
      "d /usr/share 0755 root root -"
      "d /usr/share/themes 0755 root root -"
      "d /usr/lib 0755 root root -"
      "L+ /usr/share/sounds - - - - ${pkgs.sound-theme-freedesktop}/share/sounds"
      "L+ /usr/share/unicode - - - - ${pkgs.unicode-emoji}/share/unicode"
      "L+ /usr/share/themes/adw-gtk3 - - - - ${pkgs.adw-gtk3}/share/themes/adw-gtk3"
      "L+ /usr/share/themes/adw-gtk3-dark - - - - ${pkgs.adw-gtk3}/share/themes/adw-gtk3-dark"
      "L+ /usr/share/icons - - - - /run/current-system/sw/share/icons"
      "L+ /usr/lib/polkit-gnome - - - - ${pkgs.polkit_gnome}/libexec"
    ];
  };
}
