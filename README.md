# TT-PT100-RS485

Firmware transmitter suhu untuk ESP32. MAX31865 membaca probe PT100 3 kabel sekitar sekali per detik. Hasilnya ditampilkan pada LCD I²C 20×4, dicetak ke Serial Monitor, dan tersedia melalui Modbus RTU lewat RS485. Pembacaan Modbus telah berhasil diuji dengan QModMaster.

## Wiring

| Perangkat | Pin perangkat | ESP32 |
| --- | --- | --- |
| MAX31865 | VIN / GND | 3V3 / GND |
| MAX31865 | CLK / SDO / SDI / CS | GPIO18 / GPIO19 / GPIO23 / GPIO5 |
| LCD I²C 20×4 | SDA / SCL / GND | GPIO21 / GPIO22 / GND |
| Modul RS485-to-TTL | TXD / RXD / GND | GPIO16 (RX2) / GPIO17 (TX2) / GND |
| Tombol membrane 1×4 | Common | GND |
| Tombol membrane 1×4 | MENU/BACK / UP / DOWN / OK | GPIO32 / GPIO27 / GPIO4 / GPIO25 |

- **PT100** — Set jumper MAX31865 ke mode 3-wire sesuai layout modul. Untuk probe dengan dua kabel biru yang terhubung pada sisi elemen yang sama, sambungkan keduanya ke `F+` dan `RTD+`, lalu kabel merah ke `RTD−`. Konfigurasi firmware memakai PT100 nominal 100 Ω dan resistor referensi 430 Ω. [Panduan wiring MAX31865](https://learn.adafruit.com/adafruit-max31865-rtd-pt100-amplifier/rtd-wiring-config#3-wire-sensors)
- **LCD** — Sesuaikan VCC dengan spesifikasi backpack. Jika SDA/SCL ditarik ke 5 V, gunakan level shifter I²C dua arah untuk ESP32.
- **RS485** — Gunakan modul dengan kontrol arah otomatis dan logika TTL 3,3 V. Modul dengan kontrol manual `DE`/`RE` memerlukan sambungan dan konfigurasi tambahan. Hubungkan jalur A/B modul ke adaptor USB-to-RS485 atau master sesuai label perangkat.
- **Tombol** — Firmware menggunakan pull-up internal. Menekan tombol menghubungkan pin ke GND.

## Build dan upload

Proyek memakai PlatformIO dengan environment `esp32dev` dan framework Arduino. Dependensi tercantum di [platformio.ini](platformio.ini).

```sh
pio run
pio run -t upload
pio device monitor -b 115200
```

Upload memakai port USB ESP32. Untuk memilih port tertentu, tambahkan `--upload-port COMx` pada perintah upload atau `--port COMx` pada perintah monitor. Kecepatan Serial Monitor **115200 baud** terpisah dari baud rate Modbus.

## Layar dan pengaturan

```text
TT-101        PT-100
Temp   : 87.6 °C
Com    : ok
Status : normal
```

LCD menampilkan satu angka desimal. Jika pembacaan RTD gagal, suhu tampil sebagai `--.-` dan baris status menunjukkan kondisi sensor atau kode fault. `Com` menunjukkan aktivitas Modbus yang diterima firmware dan kembali ke `off` setelah sekitar lima detik tanpa permintaan yang diproses.

- Tekan **DOWN** dari layar utama untuk membuka **DEVICE INFO**. Halaman ini menampilkan Slave ID, baud rate, dan format serial **8N1**.
- Tekan **MENU/BACK** dari layar utama untuk membuka **CONFIGURATION**. Gunakan **UP/DOWN** untuk memilih item, **OK** untuk masuk, dan **MENU/BACK** untuk kembali.
- Di **MODBUS SETTINGS**, ubah **Tag Number** (`TT-000`–`TT-999`), **Slave ID** (1–247), atau **Baud Rate** (9600 atau 19200 bps). Saat mengedit tag, **UP/DOWN** mengubah digit aktif dan **OK** maju ke digit berikutnya.
- Tekan **OK** di layar konfirmasi untuk menyimpan ke NVS. Nilai yang tersimpan dimuat kembali setelah restart. Nilai bawaan adalah `TT-101`, Slave ID **1**, dan **9600 bps**. Perubahan Slave ID atau baud rate berlaku langsung setelah penyimpanan berhasil. Sesuaikan master sebelum melanjutkan polling.
- Di **DEVICE SETTINGS → Backlight LCD**, pilih **ON** atau **OFF** dengan **UP/DOWN**, lalu konfirmasi dengan **OK**. Pilihan disimpan ke NVS. Dalam mode **OFF**, lampu padam di layar utama dan menyala sementara saat membuka menu atau **DEVICE INFO**.
- **DEVICE SETTINGS → Reset Factory** meminta konfirmasi sebelum menyimpan nilai bawaan `TT-101`, Slave ID **1**, **9600 bps**, dan backlight **ON**. Tekan **MENU/BACK** untuk membatalkan. Jika pengaturan Modbus berubah setelah reset, sesuaikan master sebelum polling lagi.
- Di **CALIBRATION**, `call zero`, `span 1`, dan `span 2` masih menampilkan `Belum tersedia`.

## Peta register Modbus

Baca menggunakan **FC04 — Read Input Registers**. Offset pada frame Modbus dimulai dari 0.

| Offset | Alamat referensi | Tipe | Isi |
| --- | --- | --- | --- |
| 0 | 30001 | INT16 | Suhu ×10. Bagi nilai dengan 10 untuk mendapatkan °C. `-32768` (`0x8000`) menandakan suhu tidak tersedia atau tidak valid. |
| 1 | 30002 | UINT16 | Status RTD. `0` normal, `1` fault MAX31865, `2` bacaan tidak valid, `3` menunggu sampel pertama. |
| 2 | 30003 | UINT16 | Kode fault MAX31865. `0` berarti tidak ada flag fault. |
| 3 | 30004 | UINT16 | Bagian angka pada tag. Contoh `101` untuk `TT-101`. |

## Uji dengan QModMaster

1. Sambungkan adaptor USB-to-RS485 ke PC dan jalur A/B modul. Pilih port COM adaptor tersebut di QModMaster.
2. Pilih **Modbus RTU**, data bits **8**, parity **None**, dan stop bits **1**. Masukkan Slave Address dan baud rate sesuai **DEVICE INFO** pada LCD.
3. Pilih **Read Input Registers (0x04)**, **Start Address 0** pada mode 0-based, dan **Number of Registers 4**.
4. Klik **Connect**, lalu jalankan satu kali baca atau aktifkan **Scan**. Contoh respons `[876, 0, 0, 101]` berarti suhu **87,6 °C**, RTD normal tanpa flag fault, dan tag **TT-101**.

### Pemecahan masalah

| Gejala | Pemeriksaan |
| --- | --- |
| Timeout atau `Com : off` | Cek port COM adaptor, Slave ID, baud rate, format 8N1, wiring A/B, dan kontrol arah modul. |
| Illegal Data Address | Pastikan fungsi FC04, offset awal 0, dan jumlah register 4. `30001` adalah alamat referensi. |
| Suhu negatif tampil sebagai angka besar | Atur interpretasi register suhu ke INT16 bertanda sebelum membagi dengan 10. |
| Suhu kosong atau fault RTD | Periksa register status dan kode fault, kabel probe, jumper 3-wire, serta kesesuaian nilai resistor referensi. |

Implementasi firmware ada di [src/main.cpp](src/main.cpp).
