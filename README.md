<div align="center">
  <p>
    <a href="https://github.com/OpenXRay">
      <img src="misc/media/OpenXRayCover.png" alt="Open for everyone" />
    </a>
  </p>
</div>

this is a fork of [OpenXRay](https://github.com/OpenXRay/xray-16) that integrates [libfpv](https://github.com/hammerill/libfpv), bringing FPV drones into S.T.A.L.K.E.R.<br/>

watch it in action [here](https://www.youtube.com/watch?v=uIS7Rcxf9Cw)<br/>

this is an early WIP, tested only on Ubuntu 26 LTS with Call of Pripyat<br/>

### install 

currently only Linux AppImage is supported. a copy of Call of Pripyat is required<br/>

1. download the AppImage from [releases](https://github.com/internetisgone/xray-16/releases)

2. `chmod +x stalker-fpv-linux-x86_64.AppImage`

3. on first launch, select the game folder in GUI, or with
    ```bash
    ./stalker-fpv-linux-x86_64.AppImage --game-dir "/path/to/Stalker Call of Pripyat"
    ```
    to choose a different folder later, run `./stalker-fpv-linux-x86_64.AppImage --setup`
    
### controls

F7 to deploy / recall drone<br/>
F8 to open libfpv overlay<br/>
R to respawn drone<br/>

### build from source

1. clone libfpv (v1.10.0) and this repo into the same dir
    ```
    .
    ├── libfpv/
    └── xray-16/
    ```
2. build libfpv. check that the standalone example works
3. build OpenXRay, and sym link the game resources. see [this guide](https://github.com/OpenXRay/xray-16/wiki/%5BEN%5D-How-to-build-and-setup-on-Linux-and-MacOS)
4. launch OpenXRay
    ```bash
    ./xray-16/bin/x86_64/ReleaseMasterGold/xr_3da -nointro
    ```
