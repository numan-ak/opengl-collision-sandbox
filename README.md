# OpenGL Collision Sandbox — Kampüs Göbeği

Gerçek zamanlı bir 3B çarpışma denetimi sahnesi. Bir döner kavşakta dönen araba yoldaki varile, kasaya ve yolu geçen insana çarpıyor. Her çarpışma, kullanılan algoritmanın adıyla ekranda anında görünüyor.

**C++17 · OpenGL 2.1 · GLFW · GLEW · GLM · ufbx**

![Kampüs Göbeği](docs/kapak.jpg)

<p align="center"><img src="docs/demo.gif" width="640" alt="Canlı demo"></p>

---

## Öne çıkanlar

| | |
|---|---|
| **3 primitif, 6 kombinasyon** | Küre, silindir ve kapsül; her çift için analitik test. Kapsül–silindir için dışbükeylik + üçlü arama, eğik silindirler için **GJK** |
| **Doğrulanmış** | `--selftest`: 1,2 milyon rastgele çiftte analitik testler ile GJK %100 aynı sonucu veriyor |
| **Geniş + dar faz** | Sınırlayıcı küre ile ön eleme; 253 çiftin ~%99'u tek bir uzaklık karşılaştırmasıyla eleniyor |
| **Çarpışma tepkisi** | Hareketi geri alma, engel boyunca kayma, ikili arama ile ayırma |
| **Orbit + Arcball** | Quaternion tabanlı Shoemake arcball, yaw/pitch orbit; `K` ile geçiş |
| **View Frustum Culling** | Gribb–Hartmann ile 6 düzlem; frustum dondurulup elenenler gri gösterilebiliyor |
| **Etkileşim** | Fareyle tıklayıp seçme (ışın + sphere tracing), zeminde sürükleme, çalışma anında nesne ekleme |
| **Atmosfer** | Gökyüzü ve güneş, sahneye bağlı sis, kodla üretilen zemin (asfalt, şerit, kaldırım), stencil'lı gölgeler |
| **Arayüz** | TrueType yazı (Türkçe karakterli), kart tabanlı paneller, çarpışma bildirimleri |

## Görüntüler

<table>
<tr>
<td width="50%"><img src="docs/carpisma.jpg" alt="Kapsül–kapsül çarpışması"><br><sub><b>Aktif çarpışmalar:</b> her çift, primitif kombinasyonu ve kullanılan algoritmayla listelenir.</sub></td>
<td width="50%"><img src="docs/primitif.jpg" alt="Primitif değişimi"><br><sub><b>T tuşu:</b> seçili nesnenin primitifi küre → silindir → kapsül değişir; 6 kombinasyon canlı denenebilir.</sub></td>
</tr>
<tr>
<td><img src="docs/gjk.jpg" alt="GJK"><br><sub><b>GJK:</b> eksenleri dik iki silindir; kapalı formun zor olduğu durumda genel çözüm.</sub></td>
<td><img src="docs/frustum.jpg" alt="Frustum culling"><br><sub><b>Frustum culling:</b> dondurulmuş görüş hacmi (sarı) ve elenen nesneler (gri).</sub></td>
</tr>
<tr>
<td><img src="docs/golge.jpg" alt="Gölgeler"><br><sub><b>Atmosfer:</b> alçak güneş, uzun mavimsi gölgeler, kodla üretilen yol ve kaldırım.</sub></td>
<td><img src="docs/kontroller.jpg" alt="Kontroller"><br><sub><b>H tuşu:</b> kontroller paneli.</sub></td>
</tr>
</table>

## Çarpışma algoritmaları

| Çift | Yöntem |
|---|---|
| Küre – Küre | Merkez uzaklığı |
| Küre – Silindir | Noktanın dolu silindire uzaklığı |
| Küre – Kapsül | Nokta–segment en yakın nokta |
| Kapsül – Kapsül | Segment–segment en kısa uzaklık (Ericson) |
| Silindir – Silindir | Paralel eksenlerde kapalı form, aksi halde **GJK** |
| Silindir – Kapsül | Uzaklık fonksiyonu dışbükey → **üçlü arama** |

## Derleme

```bash
# Ubuntu / Debian
sudo apt install libglfw3-dev libglew-dev libglm-dev
# macOS
brew install glfw glew glm

make            # derle
make run        # çalıştır
make selftest   # analitik testleri GJK ile karşılaştır
```

Windows (MSYS2) için: [WINDOWS.md](WINDOWS.md)

## Kontroller

| Girdi | İşlev |
|---|---|
| Nesneye tıkla / sürükle | Seç / zeminde taşı |
| Boş alanda sol fare (veya Shift) / WASD | Kamerayı döndür |
| Sağ fare · Tekerlek, Q/E | Kaydır · yakınlaş |
| K · F | Orbit ↔ Arcball · kamerayı sıfırla |
| Tab, 1–9 · Oklar · Z/X | Nesne seç · taşı · döndür |
| T | Primitif tipini değiştir |
| N · Delete | Nesne ekle · sil |
| R · Space | Çarpışma tepkisi · animasyon |
| B · M · G | Primitifler · modeller · gölgeler |
| C · P · H | Frustumu dondur · ekran görüntüsü · kontroller |

## Proje yapısı

```
src/main.cpp            uygulama (FbxModel, PhysObj, CollisionSystem, Camera, Frustum)
src/ufbx.h, ufbx.c      FBX yükleyici (github.com/ufbx/ufbx)
src/stb_truetype.h      TrueType yazı (github.com/nothings/stb)
src/stb_easy_font.h     yedek yazı
models/*.fbx            araba, insan, agac, kasa, varil
assets/fonts/           DejaVu Sans + lisans
tools/make_models.py    modelleri üreten Blender betiği
rapor.pdf               ayrıntılı proje raporu
```

---

<sub>Sakarya Üniversitesi Bilgisayar Mühendisliği, Bilgisayar Grafiği dersi kapsamında geliştirildi. · Numan AK</sub>
