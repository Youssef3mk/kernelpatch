# Nouveau Kernel Patches BETA Use at your own risk also this is full ai patches i am not have experience with kernel or mesa it is personal project 
also the patches dir is the tested patches other repo commits may be un tested yet 

A collection of custom patches for the Nouveau NVIDIA open-source driver, adding and improving GPU functionality.
## gpu traces : 
 [here](https://github.com/Twilight0/nouveau-dkms/discussions/51#discussion-11406458) 
## 1. Firmware

Place the GK104 firmware files in:

```bash
/lib/firmware/nouveau/
```

**GK104 Firmware**

Includes firmware required for video encoding support.


[Download GK104 Firmware](https://drive.google.com/file/d/1UH4IzzFsqT2GBo8LitySuaU2qqRyklZF/view?usp=sharing)
-then 
```bash
sudo tee /etc/dracut.conf.d/nouveau-firmware.conf >/dev/null <<'EOF'
install_items+=" /lib/firmware/nouveau/nve4_fuc1c2 /lib/firmware/nouveau/nve4_fuc409c /lib/firmware/nouveau/nve4_fuc409d /lib/firmware/nouveau/nve4_fuc41ac /lib/firmware/nouveau/nve4_fuc41ad /lib/firmware/nouveau/nve4_fuc084 /lib/firmware/nouveau/nve4_fuc085 /lib/firmware/nouveau/nve4_fuc086 /lib/firmware/nouveau/nve0_bsp /lib/firmware/nouveau/nve0_vp /lib/firmware/nouveau/nvc0_ppp "
EOF
sudo dracut --force --kver "$(uname -r)"
```
## 2. GK104 Configuration

Enable the following Nouveau options:

```bash
nouveau.config=NvGrUseFW=1 nouveau.config=NvPmEnableGating=1
```

## 3. Included Patches

These [patches](https://github.com/Youssef3mk/kernelpatch/tree/main/patches) also incorporate modifications and fixes from the following projects:

### 3.1 Nouveau DKMS project 

Repository: [Twilight0/nouveau-dkms](https://github.com/Twilight0/nouveau-dkms)   0001-Twilight0.patch 

Includes improvements for:
- GPU usage monitoring.
- VRAM usage monitoring.
- drm_show_fdinfo
- other Twilight0 fixes unrelated to gk104  removed  

### 3.2 Mesa Nouveau Fixes

Repository: [mesa-nouveau-fixes](https://github.com/Youssef3mk/mesa-git/) 
Includes:
- Mesa video decoding fixes. from  [francesco-stimola/mesa-nouveau-fixes](https://github.com/francesco-stimola/mesa-nouveau-fixes)  
- Mesa video encoding backend vaapi and opencl and nir fixes for gk104 


### 3.3 Nouveau Kernel Video Decode Fixes

Patch series: [Linux Kernel Nouveau Mailing List](https://lore.kernel.org/nouveau/20260913201225.5975-1-or.pajula@gmail.com/) 0002-video_deoce_gk104_fix.patch

Includes:
- Kernel-side video decoding fixes.

## 4. Custom AI-Assisted Patches  

In addition to the upstream and community patches, this project includes custom patches developed with AI assistance.

### Main Improvements

- **Video Encoding:** Adds video encoding support. tested in obs and brave browser 
- **BLGC / SLGC:** Adds support for BLGC and SLCG power-management features.in my card it make idle power usage from 15 - 16w  to 12-15 w
- **Reclocking Stability:** Aims to eliminate flickering during GPU reclocking. tested on card 
-  `gpu_busy_percent` - peak of GR/FB/VDEC/CE/VENC; now includes NVENC.
- `gpu_busy_detail` - `gr:%u fb:%u vdec:%u ce:%u venc:%u`.
- `video_decode_percent` - `PVLD | PPDEC | PPPP` busy percentage.
- `video_encode_percent` - `PVENC0` busy percentage.
- `mem_info_vram_total`, `mem_info_vram_used`.
- cstate  w/r    interface  /sys/kernel/debug/dri/<n>/cstate  you can chenge it by write cstate id ex : sudo echo 1    | sudo tee /sys/kernel/debug/dri/1/cstate tested on gk104 

