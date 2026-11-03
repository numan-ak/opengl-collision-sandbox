# Windows'ta Derleme ve Çalıştırma

İki yol var. Hızlıca denemek için **Yol A**, ödevde istenen şekilde kaynaktan derlemek için **Yol B**.

---

## Yol A — Hazır paket (kurulum gerektirmez)

1. `Windows_Hazir.zip` dosyasını bir klasöre çıkar (masaüstü olabilir).
2. `CALISTIR.bat` dosyasına çift tıkla. Program penceresi açılır.
3. `OZTEST.bat`: analitik çarpışma testlerini GJK ile karşılaştıran öz-testi çalıştırır.

> Windows Defender "tanınmayan uygulama" uyarısı verirse **Ek bilgi → Yine de çalıştır** de.
> `models` ve `assets` klasörleri `.exe` ile aynı yerde durmalıdır.

---

## Yol B — MSYS2 ile kaynaktan derleme (ödevde istenen yöntem)

### 1. MSYS2 kurulumu
1. https://www.msys2.org adresinden yükleyiciyi indir, varsayılan ayarlarla kur (`C:\msys64`).
2. Başlat menüsünden **"MSYS2 MINGW64"** kabuğunu aç.
   (Mor simgeli **MSYS** değil, mavi simgeli **MINGW64**. Yanlış kabukta `make` uyarı verir.)

### 2. Paketler
```bash
pacman -Syu                     # ilk seferde pencere kapanabilir, kabuğu tekrar açıp bir kez daha çalıştır
pacman -S --needed make mingw-w64-x86_64-gcc mingw-w64-x86_64-glfw mingw-w64-x86_64-glew mingw-w64-x86_64-glm
```

### 3. Derleme
Proje klasörü örneğin `C:\Users\Numan\Desktop\collision_demo` ise:
```bash
cd /c/Users/Numan/Desktop/collision_demo
make            # collision_demo.exe oluşur
make run        # çalıştırır
make selftest   # öz-test
```

### 4. Sık görülen sorunlar

| Belirti | Çözüm |
|---|---|
| `make: command not found` | `pacman -S make` |
| `GL/glew.h: No such file` | MINGW64 kabuğunda olduğundan emin ol; glew paketini kur |
| `.exe` Gezgin'den açılınca "glew32.dll bulunamadı" | Programı MINGW64 kabuğundan çalıştır **veya** `C:\msys64\mingw64\bin` içindeki `glew32.dll` ve `glfw3.dll` dosyalarını `.exe`'nin yanına kopyala |
| "models/ klasörü bulunamadı" | Programı proje klasöründen çalıştır (`make run`) |
| Pencere açılmıyor / OpenGL hatası | Ekran kartı sürücüsünü güncelle; uzak masaüstü (RDP) üzerinden OpenGL çalışmayabilir |

---

## Kontroller

| Girdi | İşlev |
|---|---|
| Nesneye tıkla / sürükle | Seç / zeminde taşı |
| Boş alanda sol fare (veya Shift) / WASD | Kamerayı döndür (Orbit ya da Arcball) |
| Sağ / orta fare sürükle | Kaydır |
| Tekerlek / Q, E | Yakınlaş / uzaklaş |
| K | Orbit ↔ Arcball |
| F | Kamerayı sıfırla |
| Tab, 1–9 | Nesne seç |
| Ok tuşları, Z / X | Seçili nesneyi taşı / döndür |
| R | Çarpışma tepkisi aç/kapat |
| Space | Animasyon |
| B / M / G | Primitifleri / modelleri / gölgeleri gizle |
| N / Delete | Nesne ekle / seçili ek nesneyi sil |
| T | Seçili nesnenin primitif tipini değiştir (Küre → Silindir → Kapsül) |
| C | Frustumu dondur (culling gösterimi) |
| P | Ekran görüntüsü (`ekran_N.bmp`) |
| H | Yardım panelini gizle |
