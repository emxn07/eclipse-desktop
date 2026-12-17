# Eclipse desktop as a Nix package: eclipsed (bar, wallpaper, notifications, idle lock),
# eclipse-launch, eclipse-lock and eclipse-msg, the helper scripts install.sh puts in
# ~/.local/bin, and the Hyprland config (share/eclipse-desktop/dots), which `eclipse-setup`
# copies to ~/.config/hypr.eclipse.
{ lib, stdenv, src, version ? "dev"
, cmake, pkg-config, wayland-scanner, patchelf, makeWrapper
, wayland, wayland-protocols, cairo, pango, libxkbcommon, systemd, pipewire, libwebp
, libjpeg_turbo, librsvg, nlohmann_json, pam
}:

let
  # Eclipse opens libjpeg.so.<JPEG_LIB_VERSION/10> at run time. Arch builds libjpeg-turbo with
  # the v8 ABI (libjpeg.so.8); nixpkgs defaults to v6.2 (libjpeg.so.62), which that name
  # never matches. Build against the v8 ABI here so the header and the library agree.
  jpeg8 = libjpeg_turbo.override { enableJpeg8 = true; };
in
stdenv.mkDerivation {
  pname = "eclipse-desktop";
  inherit version src;

  cmakeDir = "../shell";
  cmakeBuildType = "Release";

  nativeBuildInputs = [ cmake pkg-config wayland-scanner patchelf makeWrapper ];
  buildInputs = [
    wayland wayland-scanner wayland-protocols cairo pango libxkbcommon systemd pipewire libwebp
    jpeg8 librsvg nlohmann_json pam
  ];

  postInstall = ''
    for s in eclipse-shell eclipse-switch eclipse-checklist eclipse-update eclipse-serpantinum \
             eclipse-caelestia eclipse-agent eclipse-agent-local; do
      install -Dm755 ../bin/$s $out/bin/$s
    done
    # the Claude panel as an app (the launcher lists it, the dock can pin it: eclipse-agent)
    install -Dm644 -t $out/share/applications ../dots/applications/*.desktop
    install -Dm644 -t $out/share/icons/hicolor/scalable/apps ../dots/icons/*.svg

    # the config and the installer, for eclipse-setup
    cp -r ../dots $out/share/eclipse-desktop/
    install -Dm755 ../install.sh $out/share/eclipse-desktop/install.sh
    makeWrapper $out/share/eclipse-desktop/install.sh $out/bin/eclipse-setup --add-flags --nixos
  '';

  # The Hyprland config's scripts are copied into ~/.config: keep their #!/usr/bin/env lines
  # (which NixOS has) instead of a store path a garbage collection could remove later.
  dontPatchShebangs = true;

  # JPEG and SVG pictures are loaded with dlopen() when first needed; let the loader find them.
  postFixup = ''
    patchShebangs $out/bin $out/share/eclipse-desktop/install.sh
    for p in eclipsed eclipse-launch eclipse-lock; do
      patchelf --add-rpath ${lib.makeLibraryPath [ jpeg8 librsvg ]} $out/bin/$p
    done
  '';

  meta = {
    description = "Eclipse: a fast, native C++ desktop shell for Hyprland";
    homepage = "https://github.com/emxn07/eclipse-desktop";
    license = lib.licenses.agpl3Only;
    platforms = lib.platforms.linux;
    mainProgram = "eclipsed";
  };
}
