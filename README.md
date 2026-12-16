# TT-SHT31-RS485

Firmware ESP32 untuk transmitter suhu dan kelembapan relatif dengan sensor SHT31. LCD I²C 20×4 dan Serial Monitor menampilkan hasil, sementara master membaca data lewat Modbus RTU RS485. Versi ini ada di branch `sht-31`.

## Wiring

| Perangkat | Pin perangkat | ESP32 |
| --- | --- | --- |
| SHT31 I²C | VCC / GND | 3V3 / GND |
| SHT31 dan LCD I²C | SDA / SCL | GPIO21 / GPIO22 |
| LCD I²C 20×4 | GND | GND |
| Modul RS485-to-TTL | TXD / RXD / GND | GPIO16 (RX2) / GPIO17 (TX2) / GND |
| Tombol membrane 1×4 | Common | GND |
| Tombol membrane 1×4 | MENU/BACK / UP / DOWN / OK | GPIO32 / GPIO27 / GPIO4 / GPIO25 |

- **SHT31** — Firmware mencoba alamat I²C `0x44` lalu `0x45`. Sensor memakai sisi bus 3,3 V bersama ESP32. [Panduan SHT31](https://learn.adafruit.com/adafruit-sht31-d-temperature-and-humidity-sensor-breakout/pinouts)
- **LCD** — Sesuaikan VCC dengan spesifikasi backpack. Jika pull-up SDA/SCL backpack menuju 5 V, tempatkan backpack di sisi 5 V dari level shifter I²C dua arah. SHT31 dan ESP32 berada di sisi 3,3 V.
- **RS485** — Gunakan modul dengan kontrol arah otomatis dan logika TTL 3,3 V. Modul dengan kontrol manual `DE`/`RE` memerlukan penyesuaian. Hubungkan A/B ke master atau adaptor USB-to-RS485.
- **Tombol** — Firmware memakai pull-up internal. Tombol aktif ketika pin terhubung ke GND.

## Build dan upload

Gunakan PlatformIO dengan environment `esp32dev`. Dependensi tercantum di [platformio.ini](platformio.ini).

```sh
pio run
pio run -t upload
pio device monitor -b 115200
```

Port USB ESP32 dipakai untuk upload dan Serial Monitor. Master Modbus memakai jalur RS485 dan baud rate dari **DEVICE INFO**.

## Layar dan pengaturan

```text
TT-101 SHT31 COM:OK
Temp   : 28.5 °C
RH     : 61.3 %RH
Status : normal
```

LCD menampilkan satu angka desimal. Nilai yang tidak tersedia tampil sebagai `--.-`. Indikator COM kembali ke `OFF` setelah sekitar lima detik tanpa aktivitas Modbus.

- **DOWN** dari layar utama membuka **DEVICE INFO** yang berisi Slave ID, baud rate, dan format **8N1**.
- **MENU/BACK** dari layar utama membuka **CONFIGURATION**. Gunakan **UP/DOWN** untuk memilih, **OK** untuk masuk atau menyimpan, dan **MENU/BACK** untuk kembali.
- **MODBUS SETTINGS** mengatur tag `TT-000`–`TT-999`, Slave ID **1–247**, dan baud rate **9600** atau **19200 bps**. Perubahan Slave ID dan baud rate berlaku setelah konfirmasi berhasil. Sesuaikan master sebelum polling lagi.
- **DEVICE SETTINGS → Backlight LCD** menyimpan pilihan ON/OFF. Dalam mode OFF, lampu padam di layar utama dan menyala saat membuka menu atau Device Info.
- **DEVICE SETTINGS → Reset Factory** mengembalikan nilai bawaan setelah konfirmasi. Nilai bawaan adalah `TT-101`, Slave ID **1**, **9600 bps**, backlight **ON**, dan kedua offset **0**. Pengaturan tag, Modbus, dan backlight dari firmware PT100 sebelumnya tetap dapat dimuat dari NVS saat upgrade.

## Koreksi suhu dan kelembapan

Gunakan referensi suhu dan RH yang terkalibrasi. Tempatkan SHT31 dan referensi berdekatan di kondisi yang sama, lalu tunggu keduanya stabil. Untuk verifikasi RH, gunakan chamber terkendali atau referensi kelembapan yang sesuai. PIECal dalam mode simulasi RTD tidak terhubung ke SHT31 yang mengirim data digital lewat I²C.

1. Buka **CONFIGURATION → CALIBRATION**. Pilih **Temp Offset** atau **RH Offset**.
2. Atur nilai dengan **UP/DOWN** dalam langkah **0,1 °C** atau **0,1 poin %RH**. Nilai **Hasil** adalah pratinjau bacaan setelah koreksi. Sesuaikan sampai hasil cocok dengan alat referensi.
3. Tekan **OK** untuk lanjut, lalu **OK** lagi untuk menyimpan ke NVS. Koreksi yang sama berlaku pada LCD, Serial Monitor, dan Modbus.
4. Verifikasi di titik kedua bila tersedia. Koreksi ini memakai offset satu titik per parameter. Rentang pengaturan adalah **±10,0 °C** dan **±20,0 poin %RH**. Hasil RH dibatasi ke **0–100 %RH**.

Contoh dengan offset awal nol. Jika sensor membaca **59,8 %RH** dan referensi **61,3 %RH**, set **RH Offset** ke **+1,5 poin %RH**.

## Register Modbus dan uji QModMaster

Pilih port COM adaptor USB-to-RS485, mode **RTU**, format **8N1**, dan Slave ID serta baud rate sesuai **DEVICE INFO**. Gunakan **FC04 — Read Input Registers**, **Start Address 0**, dan **Number of Registers 5**.

| Offset | Alamat referensi | Tipe | Isi |
| --- | --- | --- | --- |
| 0 | 30001 | INT16 | Suhu terkoreksi ×10. Nilai `-32768` (`0x8000`) berarti tidak valid. |
| 1 | 30002 | UINT16 | Status sensor. `0` normal, `1` gangguan sensor, `2` data tidak valid, `3` menunggu sampel. |
| 2 | 30003 | UINT16 | Diagnostik SHT31. `0` tanpa gangguan komunikasi sensor, `1` sensor tidak terdeteksi atau gagal diinisialisasi, `2` transaksi pembacaan gagal. |
| 3 | 30004 | UINT16 | Bagian angka pada tag. Contoh `101` untuk `TT-101`. |
| 4 | 30005 | UINT16 | Kelembapan terkoreksi ×10. Nilai `65535` (`0xFFFF`) berarti tidak valid. |

Contoh respons `[285, 0, 0, 101, 613]` berarti **28,5 °C**, sensor normal, tag **TT-101**, dan **61,3 %RH**. Jika timeout, cocokkan port COM, **8N1**, Slave ID, baud rate, dan jalur A/B. Jika LCD menampilkan `no sensor` atau `read error`, periksa catu daya dan jalur SDA/SCL SHT31.

Implementasi firmware ada di [src/main.cpp](src/main.cpp).
