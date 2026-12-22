# Sizes: APK, Windows exe, Linux binary and AppImage, Mac executable and .app, iOS executable and .app

Stripped binaries: `-Oz`, full LTO. The Linux ones are built by `tools/linux/build-all-linux.sh --arch both` (static
libstdc++; the AppImage holds the binary, `dil.assets`, the .desktop file and the icons under the ~900 KB runtime); the
Mac ones by `tools/macos/build-all-macos.sh` (arm64 + x86_64 in one file; the zip is the signed `.app` as `ditto` packs
it, with `dil.assets`, the icon and, for an app, `libpdfium.dylib`). Each platform's columns are filled on its own
machine; `tools/linux/size-table.sh` keeps the others' values. The iOS ones are `tools/ios/build-all-ios.sh` (the
simulator's fat build, and `--sdk device`'s single arm64 slice, which is what the App Store would thin an app to; the zip
is that unsigned device `.app` as `ditto` packs it, `dil.assets`, the icons and the privacy manifest in it).

| app | APK | Windows exe | Linux x86_64 binary | x86_64 AppImage | Linux aarch64 binary | aarch64 AppImage | macOS executable (universal) | macOS .app zip | iOS simulator executable (x86_64 + arm64) | iOS device executable (arm64) | iOS device .app zip (arm64) |
|---|---|---|---|---|---|---|---|---|---|---|---|
| an app | - | - | - | - | - | - | 3225 KB | 2188 KB | 3230 KB | 1551 KB | 1331 KB |
| blank | 256 KB | - | 618 KB | 1214 KB | 582 KB | 1219 KB | 1018 KB | 484 KB | 1039 KB | 527 KB | 248 KB |
| btprobe | 372 KB | - | 835 KB | 1306 KB | 766 KB | 1311 KB | 1504 KB | 732 KB | 1525 KB | 757 KB | 370 KB |
| cupertino | - | - | 1053 KB | 1382 KB | 955 KB | 1403 KB | 1790 KB | 889 KB | 1811 KB | 883 KB | 450 KB |
| demo | 757 KB | - | 1511 KB | 1626 KB | 1343 KB | 1667 KB | 2594 KB | 1355 KB | 2615 KB | 1239 KB | 728 KB |
| docpage | 328 KB | - | 750 KB | 1274 KB | 699 KB | 1279 KB | 1260 KB | 619 KB | 1296 KB | 640 KB | 313 KB |
| effects | 196 KB | - | 517 KB | 1162 KB | 493 KB | 1163 KB | 839 KB | 368 KB | 860 KB | 444 KB | 192 KB |
| fetch | 476 KB | - | 973 KB | 1398 KB | 888 KB | 1403 KB | 1682 KB | 894 KB | 1704 KB | 824 KB | 440 KB |
| fluent | - | - | 1071 KB | 1386 KB | 972 KB | 1411 KB | 1823 KB | 909 KB | 1844 KB | 900 KB | 460 KB |
| icons | 292 KB | - | 692 KB | 1242 KB | 645 KB | 1243 KB | 1147 KB | 552 KB | 1184 KB | 576 KB | 281 KB |
| materialyou | - | - | 1220 KB | 1554 KB | 1080 KB | 1579 KB | 2114 KB | 1174 KB | 2135 KB | 1015 KB | 663 KB |
| menuprobe | - | - | - | - | - | - | 1163 KB | 563 KB | 1184 KB | 592 KB | 287 KB |
| multiwin | - | - | 773 KB | 1278 KB | 715 KB | 1283 KB | 1292 KB | 639 KB | 1329 KB | 657 KB | 324 KB |
| notes | 356 KB | - | 802 KB | 1290 KB | 742 KB | 1299 KB | 1340 KB | 661 KB | 1361 KB | 673 KB | 336 KB |
| notifywork | - | - | 760 KB | 1282 KB | 703 KB | 1283 KB | 1295 KB | 640 KB | 1316 KB | 644 KB | 318 KB |
| openprobe | 204 KB | - | 533 KB | 1174 KB | 507 KB | 1171 KB | 855 KB | 386 KB | 892 KB | 444 KB | 201 KB |
| an app | 1870 KB | - | 2972 KB | 2430 KB | 2651 KB | 2459 KB | 4568 KB | 2636 KB | 4555 KB | 2123 KB | 1439 KB |
| pickprobe | 272 KB | - | 1034 KB | 1350 KB | 980 KB | 1339 KB | 1116 KB | 533 KB | 1104 KB | 544 KB | 259 KB |
| an app | 2918 KB | - | 3856 KB | 2946 KB | 3335 KB | 2987 KB | 6067 KB | 3607 KB | 6056 KB | 2760 KB | 2011 KB |
| qry | 640 KB | - | 1264 KB | 1566 KB | 1190 KB | 1571 KB | 2259 KB | 1235 KB | 2264 KB | 1112 KB | 613 KB |
| an app | 930 KB | - | 1396 KB | 1690 KB | 1304 KB | 1703 KB | 2484 KB | 1466 KB | 2489 KB | 1209 KB | 795 KB |
| an app | 4999 KB | - | 4321 KB | 6014 KB | 3851 KB | 5935 KB | 6320 KB | 9574 KB | 6310 KB | 2902 KB | 4527 KB |
| reorderprobe | 256 KB | - | 616 KB | 1214 KB | 580 KB | 1215 KB | 1018 KB | 481 KB | 1039 KB | 527 KB | 247 KB |
| sql | 596 KB | - | 1198 KB | 1534 KB | 1132 KB | 1539 KB | 2146 KB | 1163 KB | 2135 KB | 1031 KB | 577 KB |
| winprobe | 260 KB | - | 619 KB | 1218 KB | 583 KB | 1219 KB | 1018 KB | 486 KB | 1055 KB | 527 KB | 250 KB |
