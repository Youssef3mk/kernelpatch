# Nouveau Kernel Patches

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

### 3.2 Mesa Nouveau Fixes

Repository: [francesco-stimola/mesa-nouveau-fixes](https://github.com/francesco-stimola/mesa-nouveau-fixes)

Includes:
- Mesa video decoding fixes.

### 3.3 Nouveau Kernel Video Decode Fixes

Patch series: [Linux Kernel Nouveau Mailing List](https://lore.kernel.org/nouveau/20260913201225.5975-1-or.pajula@gmail.com/) 0002-video_deoce_gk104_fix.patch

Includes:
- Kernel-side video decoding fixes.

## 4. Custom AI-Assisted Patches  0003_free_flick_video_encode_blgc_slcg_gk104.patch

In addition to the upstream and community patches, this project includes custom patches developed with AI assistance.

### Main Improvements

- **Video Encoding:** Adds video encoding support. tested in obs and brave browser 
- **BLGC / SLGC:** Adds support for BLGC and SLCG power-management features.in my card it make idle power usage from 15 - 16w  to 12-15 w
- **Reclocking Stability:** Aims to eliminate flickering during GPU reclocking. tested on card 
