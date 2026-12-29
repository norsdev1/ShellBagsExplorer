# ShellBagsExplorer

[English](README.md) · **Türkçe**

ShellBagsExplorer, bilgisayarda açılmış klasörleri gösterir. Klasör sonradan silinmiş ya da artık takılı olmayan bir USB'de olsa bile listede kalır. Windows bu listeyi registry'de (ShellBags) tutar. FiveM ve diğer oyunlarda manuel PC kontrolü için yapıldı.

made by Nors

## Kullanım
`build\ShellBagsExplorer.exe`'yi çalıştır. Windows yönetici izni ister, çünkü kullanıcıların registry dosyaları korunur. Windows 10 veya 11 (64 bit) yeterli, başka bir şey gerekmez.

## Neler gösterir
- **Last Opened**: Klasörün kullanıldığı bilinen en son saat (kendisi açılmış ya da içindeki bir klasöre geçilmiş). Windows her açılışı kaydetmez, yani daha sonra da açılmış olabilir. Saatin nereden geldiği detaylarda yazar.
- **Status**

| Durum | Anlamı |
|---|---|
| On disk | O yolda bir klasör var |
| Recreated | O yolda bir klasör var ama kayıttaki değil: silinip yeniden oluşturulmuş ya da bu harf artık başka bir diskte. Güncellemeler de buna yol açar |
| Moved | Klasörün adı değişmiş veya taşınmış. Şimdiki yeri detaylarda yazar |
| Deleted | Klasör yok. Geri Dönüşüm Kutusu'ndaysa detaylarda yazar |
| Not connected | Bu harfte bir disk şu an yok |
| - | Diskte değil: sistem klasörleri, telefon, ağ, arşiv içi |

- **Type**: klasör, disk, arşiv (açılmış zip veya rar), arşiv içi, telefon, ağ, Denetim Masası ve diğerleri. **Search**, Gezgin'de yapılmış bir aramadır: hangi klasörde arandığı yolda yazar. Aranan kelime burada kayıtlı olmaz.
- **Detaylar** (satıra çift tıkla): ilk ve son açılış, klasörün oluşturulma ve değiştirilme tarihleri (kayıttaki ve şu an diskteki), MFT kaydı, görünüm ayarları, Windows kaydetmişse arşivin indirildiği adres, registry anahtarı ve ham veri.

Bilgisayardaki tüm kullanıcıları okur, registry log dosyalarındaki son değişiklikleri uygular ve registry'den silinmiş kayıtları kurtarır. Kaydın sadece bir kısmı kurtarılabildiyse klasör `(name lost)` (adı kayıp) veya `(parent lost)` (üst klasörü kayıp) olarak görünür.

## Filtreler
Açık olan filtreler birlikte çalışır: **Deleted** + **Since logon**, son oturum açılışından beri kullanılmış silinmiş klasörleri gösterir.

| Filtre | Ne gösterir |
|---|---|
| Since logon | Son oturum açılışından beri kullanılan klasörler |
| On disk / Deleted / Moved | Durumu bu olan klasörler |
| Archives | Açılmış zip, rar ve diğer arşivler, içlerindeki klasörler |

Arama kutusu bir klasörün tüm değerlerinde arar. Registry'den silinmiş kayıtları görmek için `(recovered)` (Windows da eskileri kendisi siler), açılmamış ama simge konumu kaydedilmiş dosya ve klasörler için `(icon)` yaz.

## ShellBags Bypass
**ShellBags Bypass** butonu, ShellBags'in silindiğine, temizlendiğine veya kayıt tutmasının engellendiğine dair izleri arar:

| Kontrol | Neye bakar |
|---|---|
| ShellBags missing | Liste hiç yok mu |
| ShellBags deleted | Registry dosyasında silinmiş eski bir liste veya çok sayıda silinmiş kayıt var mı |
| Missing entries | Listelerde eksik numara var mı (tek tek klasör silinmiş gibi) |
| Record history | Kayıt çok mu az, en eskisi Windows'tan çok mu yeni |
| Recording stopped | Son 7 günde yeni kayıt var mı |
| Folder limit | `BagMRU Size` eski klasörleri düşürecek kadar küçültülmüş mü |
| Recording blocked | Kullanıcının anahtarlara yazma izni kaldırılmış mı |
| UsrClass.dat replaced | Registry dosyası kullanıcıdan daha mı yeni |

FAIL net bir işarettir, WARN "yakından bak" demektir. Temizlik programları da bunların bazılarına yol açar. Kopyalanmış dosyalar açıkken bu butonun yerinde **Back to this PC** (bu bilgisayara dön) olur.

## Kontroller
- Sıralamak için sütun başlığına tıkla. Boyutlandırmak için başlıkların arasındaki veya detayların üstündeki çizgiyi sürükle.
- Klasöre sağ tıklayınca detaylarını gösterebilir, detaylarını, adını veya yolunu kopyalayabilir, klasörü ya da registry anahtarını açabilirsin. **Open folder** Gezgin'i kullanır, yani Windows bu açılışı da kaydeder.
- Detay satırını kopyalamak için sağ tıkla.
- Tuşlar: F5 yenile · Ctrl+F ara · Enter detaylar · Ctrl+C seçili klasörü kopyala · Yukarı / Aşağı / PgUp / PgDn / Home / End gezin · Esc menüyü kapat, aramayı temizle veya detayları kapat.
- Kopyalanmış dosyaları okumak için `UsrClass.dat` ve `NTUSER.DAT` dosyalarını (ya da bulundukları klasörü) exe'nin üstüne bırak veya `ShellBagsExplorer.exe <dosyalar veya klasör>` çalıştır. `.LOG1` ve `.LOG2` dosyaları yanlarında dursun. Bu durumda klasörlerin durumu kontrol edilmez.

ShellBags'te hiçbir şeyi değiştirmez. Okurken registry'nin geçici bir kopyasını Temp klasörüne yazar ve sonra siler. Beklenmedik şekilde kapanırsa exe'nin yanına `ShellBagsExplorer-error.txt` yazar.

## Kaynak kod
- `src/core`: registry hive okuyucu, shell item'lar, klasör listesi ve kurtarma.
- `src/win`: kullanıcıların registry dosyalarını okuma, klasör durumu, bypass kontrolleri ve pencere.
- `tests/selftest.cpp`: `src/core` testleri: `g++ -std=c++17 tests/selftest.cpp src/core/*.cpp -o selftest && ./selftest`

## Derleme
Üçüncü taraf kütüphane kullanmaz, sadece Windows'un kendisini kullanır. MinGW-w64 ile `build.bat` (Windows) veya `./build_mingw.sh` (Linux) çalıştır.
