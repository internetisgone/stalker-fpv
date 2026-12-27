Stalker FPV is a fork of [OpenXRay](https://github.com/OpenXRay/xray-16) that integrates [libfpv](https://github.com/hammerill/libfpv), bringing FPV drone mechanics into S.T.A.L.K.E.R.<br/>

watch it in action [here](https://www.youtube.com/watch?v=NcdKnVOzAw8)<br/>

this is an early WIP, tested only with S.T.A.L.K.E.R.: Call of Pripyat on Ubuntu 24 and 26 LTS<br/>

## install and play (Linux only for now)

a copy of Call of Pripyat (v1.6.02, not enchanced edition) is required<br/>

1. download the AppImage from [releases](https://github.com/internetisgone/stalker-fpv/releases)

2. make it executable
```bash
chmod +x stalker-fpv-linux-x86_64.AppImage
```

3. on first launch, select the game folder in GUI, or with
```bash
./stalker-fpv-linux-x86_64.AppImage --game-dir "/path/to/Stalker Call of Pripyat"
```
to choose a different folder later, run `./stalker-fpv-linux-x86_64.AppImage --setup`<br/>
to skip intro, add the `-nointro` flag<br/>

4. once a map is loaded,<br/>
press F7 deploy / recall drone<br/>
press F8 to open libfpv overlay, where u can set up radio/gamepad, rates, camera, osd, etc<br/>
press R to respawn drone<br/>

## build from source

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

## todo
- windows release
- test with other games supported by OpenXRay (Clear Sky and Call of Chernobyl)
