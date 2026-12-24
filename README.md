<div align="center">
  <p>
    <a href="https://github.com/OpenXRay">
      <img src="misc/media/OpenXRayCover.png" alt="Open for everyone" />
    </a>
  </p>
</div>

this is a fork of [OpenXRay](https://github.com/OpenXRay/xray-16) that integrates [libfpv](https://github.com/hammerill/libfpv), bringing FPV drones into S.T.A.L.K.E.R.<br/>

watch it in action [here](https://www.youtube.com/watch?v=uIS7Rcxf9Cw)<br/>

this is an early WIP, tested only on Ubuntu with Call of Pripyat<br/>

### build and run 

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

### controls

F7 to deploy / recall drone<br/>
F8 to open libfpv overlay<br/>
R to respawn drone<br/>
