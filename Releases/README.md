# ios-lavender v0.2.0

iOS 16.7.16 (20H392, the iPhone X userland) on Apple's XNU kernel, for the **Xiaomi Redmi Note 7 (`lavender`) only**. An experiment: usable to look at and play with, not a phone to depend on.

| File | What |
| --- | --- |
| `ios-lavender-v0.2.0.img` | Normal image: Apple logo, no start-up text, no log over USB, no commands from a computer |
| `ios-lavender-v0.2.0-debug.img` | Same kernel and drivers, with start-up text, a live log over USB and test commands. **Any computer it is plugged into can read the log and control the phone.** Needed once, to put the firmware on the card |
| `SHA256SUMS` | Checksums of both |

The images hold the kernel, its device tree and the loader. They hold **no Apple system files, no firmware and nothing from the test phone** (no serial number, address, SIM, Wi-Fi or location data). You make the iOS root file system yourself, on a microSD card, from Apple's IPSW.

## Works

- **Screen, touch, buttons, brightness**, home screen, app library, Settings, Safari, Photos, Maps
- **Camera** (new): photos with the rear camera (12 megapixels in good light) and the front one, focus, zoom, video with sound, **Live Photos**. Photos are JPEG, not HEIC
- **GPU**: Adreno 512 with its own driver and Metal plug-in, at 600 MHz under load. New: Photos, Messages and the screenshot editor draw with it too
- **Faster** (new): the big cores run at up to 2150 MHz instead of 1747 while the phone is cool, and the lock screen comes about 20 seconds sooner
- **Calls** with sound: earpiece, loudspeaker, headphones with their microphone, volume, mute, ringtone. New: the call screen's black areas should be gone (seen in a test, not yet in a real call)
- **Texts**: incoming. Outgoing ones are held back unless you allow them (see "Good to know")
- **Mobile data and Wi-Fi** (WPA2)
- **GPS**, with directions in Maps
- **Sound**: speaker, earpiece, headphones, microphone, keyboard clicks, volume keys
- **Flashlight** (new): Control Center and lock screen
- **Sensors** (new): auto-rotate, auto-brightness, screen off at the ear
- **Battery** level, charging and temperature
- **USB** network to a computer

## Works partly

- **Bluetooth** (new): on, off, searching and pairing work. Sound over Bluetooth is not tried yet
- **Camera**: made for the test phone's sensors (rear Samsung S5KGM1, front OmniVision OV13855, both by O-Film). Redmi Note 7 with other sensors get no picture yet. In poor light video has fewer pictures a second. In good light a Live Photo ends a little early
- **Compass and step counter** (new): they give values, but nobody has walked with them yet
- **Location with Wi-Fi on**: Apple's Wi-Fi location service can place you wrongly, if it has a wrong entry for a router near you. With Wi-Fi off, GPS is used
- **Computer sync**: the phone can appear as an iPhone and files can be copied, but backups fail
- **Metal**: argument buffers, Metal Performance Shaders, multisampling and some Core Image effects are missing. Some effects look wrong
- **Photos**: some pictures at the end of the grid stay grey
- **Widgets and wallpaper**: some widgets crash or stay grey; photo wallpapers cannot be set
- **Music** opens; Apple's online catalogue is not available and playing your own songs is not tested

## Does not work

- Portrait mode (the depth sensor is not used yet), HEIC photos
- Measure crashes; other AR apps are not tried
- Fingerprint reader
- WPA3-only Wi-Fi networks
- Siri's answers, and the online part of Podcasts, Weather and Stocks: Apple's servers want proof of a genuine Apple device, and this port does not fake it
- Haptics: untested, the test phone's motor is broken

## Before you start

- The bootloader must be unlocked. Unlocking erases the phone.
- **Back up your boot partition** (OrangeFox or TWRP: Backup, Boot) and copy the backup to a computer.
- iOS only reads the phone's internal storage. Android and its data stay as they are.
- You need a microSD card of 32 GB or more. **Everything on it is erased.**
- **Emergency calls were never tested.** Do not rely on this phone for them.
- There is no passcode and no data protection, and iOS's code signing checks are mostly off. Keep private data off it.

## Coming from v0.1.0

The new image should start with the old card (not tried), but the camera, sensors, flashlight button and Bluetooth fix need new files on it: the files of step 1.3 that you do not have yet, a newly built `sweet-SweetMetal`, the launchd jobs that are new in step 1.3 (sensors, `camd`, `vided`, and `client` for Bluetooth) and the firmware and camera settings of step 2. A driver file that is missing is left out, and iOS starts without it.

## 1. Make the iOS root file system (microSD card)

You need Linux or WSL 2 with about 60 GB free, and these programs: [`apfs-fuse`](https://github.com/sgan81/apfs-fuse), `hfsprogs`, `rsync`, `gdisk`, `python3`. This is the way the test phone's card was made, step by step over months; doing all of it in one go on a new card has not been tried.

1. Get the IPSW for **iPhone10,3, iOS 16.7.16, build 20H392** from Apple and unpack it. Three disk images matter:

   ```sh
   unzip iPhone10,3*20H392*.ipsw -d ipsw
   ls ipsw/087-86698-044.dmg ipsw/087-86593-047.dmg ipsw/087-86715-047.dmg    # OS, SystemOS, AppOS
   ```

2. Build the image, then apply this port's changes. `SweetAudio` is the sound plug-in; the `build-*.sh` scripts need clang, lld and an iPhoneOS 16.5 SDK in `~/theos-sdks`:

   ```sh
   git clone https://github.com/sanrobin/ios-lavender && cd ios-lavender
   mkdir -p ~/out
   sh tools/ios/build-audio.sh ~/out
   sudo bash tools/mkiosroot.sh ../ipsw/087-86698-044.dmg ../ipsw/087-86593-047.dmg ../ipsw/087-86715-047.dmg ios16-root.img 24G
   sudo mkdir -p /mnt/ios && sudo mount -t hfsplus -o loop,force ios16-root.img /mnt/ios
   sudo python3 tools/sweet-root-tweaks.py /mnt/ios ~/out/SweetAudio
   ```

3. Add the drivers that run inside iOS, all under `/mnt/ios/private/var/`. How each is built is at the top of its script:

   | File on the card | From |
   | --- | --- |
   | `sweet-gputest`, `sweet-SweetMetal`, `sweet-SweetMetal.plist` | `tools/ios/build.sh`, then `mk-air-ios.sh` and `build-air.sh`: the GPU's Metal plug-in and the helper that installs it at every start |
   | `sweet-SweetBaseband.dylib` | `tools/ios/build-baseband.sh`: calls, texts, mobile data |
   | `sweet-bluetool`, `sweet-gpsd`, `sweet-gpsmodel.dylib`, `sweet-bluefix.dylib` | `tools/ios/build-daemons.sh`: Bluetooth and GPS |
   | `sweet-camd`, `sweet-vided`, `sweet-camfix.dylib`, `sweet-camapp.dylib` | the same script: camera and video |
   | `sweet-sensord`, `sweet-flashlight.dylib`, `sweet-linear.dylib` | the same script: sensors, flashlight, picture previews in Messages |

   Also write the names of the apps that may use Metal into `sweet-metal-apps` there, on one line: `Maps PhotosPosterProvider ScreenshotServicesService MobileSlideShow MobileSMS`.

   Then register the drivers with launchd:

   ```sh
   P=/mnt/ios/System/Library/xpc/launchd.plist; sudo cp $P l0
   python3 tools/ios/add-launchd-job.py l0 l1 org.sweet.gputest /private/var/sweet-gputest
   python3 tools/ios/add-commcenter-job.py l1 l2 /mnt/ios
   python3 tools/ios/add-radio-jobs.py l2 l3 client
   python3 tools/ios/add-sensor-job.py l3 l4
   python3 tools/ios/add-job.py l4 l5 camd
   python3 tools/ios/add-job.py l5 l6 vided
   sudo cp l6 $P && sudo umount /mnt/ios
   ```

4. Write the card. **Check the device name twice: this erases it.** The partition must be called `iosroot`, and at least 5 MB must stay free after it (the kernel keeps its log there):

   ```sh
   lsblk                                    # find the card, for example /dev/sdX
   sudo sgdisk -Z /dev/sdX
   sudo sgdisk -n 1:2048:50333695 -t 1:AF00 -c 1:iosroot /dev/sdX
   sudo dd if=ios16-root.img of=/dev/sdX1 bs=4M conv=fsync status=progress
   ```

5. Put the card into the phone.

## 2. Put the firmware on the card (once)

The GPU, the sound processor, Bluetooth and the video encoder need Xiaomi's/Qualcomm's firmware, which cannot be given out. Take it from your own phone, in recovery: `a530_pm4.fw` and `a530_pfp.fw` from `/vendor/firmware`, and `adsp.*`, `crbtfw21.tlv` and `crnv21.bin` from the firmware partitions. The modem and Wi-Fi firmware is read from the phone itself.

Start the **debug** image with `fastboot boot`, wait for the USB network (phone `192.168.7.2`, computer `192.168.7.1`), then:

```sh
python tools/sweet-gpu.py FOLDER-WITH-GPU-FIRMWARE
python tools/sweet-gpu.py --cmd "gpu savefw"
python tools/sweet-adsp.py --card FOLDER-WITH-ADSP-FIRMWARE
```

For Bluetooth, copy the two files to the card under these names:

```sh
python tools/sweet-file.py put crbtfw21.tlv /private/var/sweet-crbtfw21.tlv
python tools/sweet-file.py put crnv21.bin /private/var/sweet-crnv21.bin
```

For the sensors, copy the phone's own calibration, `sensors/sns.reg` from the persist partition (only read that partition). For video, copy `venus.mdt`, `venus.b02`, `venus.b03` and `venus.b04` from the modem firmware partition:

```sh
python tools/sweet-file.py put sns.reg /private/var/sweet-sns.reg
for i in mdt b02 b03 b04; do python tools/sweet-file.py put venus.$i /private/var/sweet-venus.$i; done
```

For the camera, copy the folder `/vendor/lib` of the phone's Android to the computer and make the settings from it:

```sh
python tools/camera-tables.py FOLDER-WITH-VENDOR-LIB
python tools/mkcamera.py sweet-camera.conf
python tools/sweet-file.py put sweet-camera.conf /private/var/sweet-camera.conf
```

Restart. The first start takes several minutes, and the first unlock is slow, because shaders are compiled once.

## 3. Start iOS

Turn the phone off, hold **Volume Down + Power** until FASTBOOT shows, and connect it.

**Method A: start once, nothing is written (recommended)**

```sh
fastboot boot ios-lavender-v0.2.0.img
```

The next restart is Android again.

**Method B: write it to the boot partition**

```sh
fastboot flash boot ios-lavender-v0.2.0.img
fastboot reboot
```

**This version has only been started with method A so far.** An earlier one was flashed and started, but had no sound and no USB; both have been fixed since, and the fix still has to be seen from the boot partition.

iOS then starts by itself, and Android does not until you put its boot image back. Never write it to any other partition.

## Back to Android

Method A: hold Power until the phone restarts. Method B: Volume Down + Power, then

```sh
fastboot flash boot YOUR-BOOT-BACKUP.img
fastboot reboot
```

You can also restore the Boot backup in recovery (Volume Up + Power).

## Good to know

- **Outgoing texts** are held back because iOS may send paid activation texts by itself. To allow them, create an empty file `/private/var/sweet-radio-send` on the card.
- **Mobile data** counts as usual. Data roaming follows iOS's own switch.
- **Clock**: right after the first network connection.
- **Black screen or a stop?** Hold Power about 10 seconds. The kernel's last log is on the card; `tools/sweet-log.py` reads it.
- More: [README](../README.md), and [NOTES.md](../NOTES.md) for every detail.
