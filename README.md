# Kampüs Göbeği — 3B Sahne, FBX Modeller ve Çarpışma Denetimi

**Bilgisayar Grafiği — Ödev I** · Sakarya Üniversitesi Bilgisayar Mühendisliği
Numan AK · B221210105

OpenGL 2.1 + C++17 ile 5 FBX modelli, çarpışma denetimli ve etkileşimli bir 3B sahne.
Kampüs içindeki bir döner kavşakta dönen araba; yoldaki varile, kasaya ve yolu geçen insana çarpar.

## Özellikler

- **FBX yükleme (ufbx):** eksen/birim dönüşümü, üçgenleme, materyal rengi, VBO ile çizim
- **Çarpışma primitifleri:** küre, silindir, kapsül. Model AABB'sinden otomatik boyut ve eksen, keyfi eksen yönü, renk kodlu wireframe
- **Çarpışma denetimi:** sınırlayıcı küre ile geniş faz + 6 kombinasyonun tamamı için analitik dar faz
  - kapsül–silindir: dışbükeylik + üçlü arama
  - eksenleri paralel olmayan silindirler: GJK
- **Aktif çarpışmalar paneli:** her çift için kullanılan algoritma (ör. Silindir-Kapsül · üçlü arama)
- **Doğrulama:** `--selftest` analitik testleri GJK ile karşılaştırır (1,2 milyon çiftte %100 uyum)
- **Çarpışma tepkisi:** hareketi geri alma, engel boyunca kayma, ikili arama ile ayırma
- **Kamera:** Orbit ve quaternion tabanlı Arcball (Shoemake)
- **View Frustum Culling:** 6 düzlem (Gribb–Hartmann), frustumu dondurup görselleştirme
- **Fare ile etkileşim:** ışın + sphere tracing ile seçme, zeminde sürükleme, N ile nesne ekleme
- **Zemin ve düzlemsel gölgeler** (stencil ile)
- **Görsel tasarım:** altın saat ışığı, gökyüzü ve güneş, sahneye bağlı sis, prosedürel zemin (asfalt, şerit, kaldırım, döşeme), Blinn-Phong ve kenar ışığı
- **Arayüz:** TrueType (Türkçe karakterli) kart tabanlı panel, durum rozetleri, çarpışma bildirimleri, kontroller paneli (H)

## Derleme

```bash
# Ubuntu / Debian
sudo apt install libglfw3-dev libglew-dev libglm-dev
# macOS
brew install glfw glew glm

make          # derle
make run      # çalıştır
make selftest # analitik vs GJK öz-testi
```

Windows (MSYS2) için: [WINDOWS.md](WINDOWS.md)

## Kontroller

| Girdi | İşlev |
|---|---|
| Nesneye tıkla / sürükle | Seç / zeminde taşı |
| Boş alanda sol fare / WASD | Döndür |
| Sağ fare | Kaydır |
| Tekerlek / Q, E | Yakınlaş |
| K | Orbit ↔ Arcball |
| Tab, 1–9 / Oklar / Z, X | Nesne seç / taşı / döndür |
| R | Çarpışma tepkisi |
| C | Frustumu dondur |
| N / Delete | Nesne ekle / sil |
| T | Seçili nesnenin primitif tipini değiştir |
| G | Gölgeler |
| Space, B, M, H, P, F | Animasyon, primitif, model, yardım, ekran görüntüsü, kamerayı sıfırla |

## Proje yapısı

```
src/main.cpp            uygulama
src/ufbx.h, ufbx.c      FBX yükleyici (github.com/ufbx/ufbx)
src/stb_truetype.h      TrueType yazı (github.com/nothings/stb)
src/stb_easy_font.h     yedek yazı
assets/fonts/           DejaVu Sans + lisans
models/*.fbx            araba, insan, agac, kasa, varil (model1..5.fbx adları da tanınır)
tools/make_models.py    modelleri üreten Blender betiği
rapor.pdf               proje raporu
```
