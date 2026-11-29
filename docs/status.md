# Текущий статус

Обновлено: 2026-11-29.

## Branch

`feat/rust-dsp-leaves` от `main` (шаг 2 влит в PR #21): шаг 3 переноса на Rust — листовые
блоки DSP и оракул. С `BEAT_LEVELER_RUST=OFF` (по умолчанию) звук тот же, что в `main`,
кроме последних битов из-за `-ffp-contract=off` (см. «Проверено»).
Не влита старая ветка `feat/real-kit-manifest` (сентябрь, конфликтует с `main`).

## Now

- Шаг 3 переноса на Rust: `GainStage`, `AnalysisFilter`, `DelayLine` и `LengthMacro` в
  `beat-leveler-core`, крейт `beat-event` с `OnsetEvent` и `EventProvenance` (раскладка
  сверяется с `src/dsp/Event.h` в `test_rust_ffi.cpp`). C ABI версии 3, адаптер
  `src/rust/RustDsp.h`. С `RUST=ON` плагин берёт из Rust In/Out Gain и Length → Hold и
  Release. Оракул `tests/test_rust_oracle.cpp` требует побитового совпадения C++ и Rust;
  для этого `beat_leveler_dsp` теперь собирается с `-ffp-contract=off`.
- Шаг 2 переноса на Rust: крейт `beat-leveler-core` (`no_std` без `alloc`) — порты
  `SnapshotBuffer`, `LevelTap`, `HitTelemetry` и писателя `HitScope` с тем же
  поведением. C ABI в `beat-leveler-ffi`: opaque handles, `*_new`/`*_free` — единственные
  выделения, ABI версии 2. Осциллограф (около 1 МБ) строится на месте через
  `Zeroable`/`zeroed_in`, не на стеке. `src/plugin/RustTelemetry.h` прячет C ABI за
  интерфейсом C++-классов, `PluginProcessor` выбирает реализацию по `BEAT_LEVELER_RUST`;
  редактор не менялся. Плагин с `ON` линкует Rust статически. README и AGENTS.md:
  Rust через rustup нужен каждому разработчику, PR проверяются с `ON` и `OFF`.
- Шаг 1: workspace `rust/`, toolchain 1.100.0, `cmake/Rust.cmake` (cargo на каждую
  архитектуру и `lipo`), опция `BEAT_LEVELER_RUST`, `make test RUST=ON|OFF`, `make rust-header`.
- Принято [решение 0002](decisions/0002-rust-core.md): ядро `src/dsp/` и писательская
  сторона телеметрии переходят на Rust за C ABI, JUCE-адаптер, редактор и `tools/`
  остаются на C++. Перенос идёт в `main` за опцией `BEAT_LEVELER_RUST` (по умолчанию
  `OFF`), шаги 1–7 — в `plan.md`, раздел «Перенос ядра на Rust». Контракт с
  `beat-equalizer` держится независимо от языка: модель события, формула потока,
  воспроизводимость, эталонные векторы.
- 0.15.1 — `HitScope` передаёт кадр редактору через `SnapshotBuffer<T>`
  (`src/plugin/SnapshotBuffer.h`, тройной буфер, один писатель и один читатель, без
  блокировок и ожидания). Раньше два слота: при двух `publish` за время одного
  копирования аудиопоток перезаписывал слот, который читал редактор, и кадр рвался.
  `reset()` тоже публикует пустой кадр через буфер, а не пишет в общие слоты.
- Автономный `beat_leveler_dsp`: потоковые spectral-flux detector, level meter и
  `StreamingLeveler` для mono/stereo с общей 56 ms lookahead latency.
- Development AU/VST3/Standalone на JUCE. Параметры: Strength, Target (Auto/Manual),
  Level, Hold (120 мс), Release (8 мс) и Curve, Mode (Both/Cut loud/Lift quiet),
  Detect from (Stereo/Mid/Peak), Dry/Wet. ID параметров не менялись.
- 0.10.0 — собственный дизайн редактора 980×640: тёмная приборная панель, мятный —
  настройки и вход, янтарный — то, что меняет плагин, и выход. Горизонтальные
  слайдеры со значением справа от шкалы, сегментные кнопки вместо выпадающих списков, метры
  INPUT/OUTPUT (peak/RMS, удержание пика) и GAIN текущего удара, осциллограф IN/OUT
  на два такта в одной панели, нижняя строка: удары, пик, разброс.
- 0.15.0 — переключатель Stereo / Mono в шапке (`channel_mode`): Stereo меряет оба
  канала и рисует L и R в IN и OUT; Mono рисует одну линию и меряет выбранный канал
  стерео-входа — L, R или L+R (`mono_channel`, кнопки рядом, видны только в Mono).
  Peak — кнопка в Advanced (`detect_peak`, только Stereo). `detect_source` снят,
  сессии мигрируют (Mid → Mono, Peak → Stereo + Peak). Метры INPUT/OUTPUT по-прежнему
  показывают оба канала.
- 0.14.0 — огибающая gain поверх осциллографа: единица между полосами IN и OUT,
  подъёмы вверх, срезы вниз, ±12 dB. `StreamingLeveler::process` пишет gain каждого
  выходного отсчёта в необязательный span, `HitScope` хранит минимум/максимум по столбцу.
- 0.13.0 — ручка Detect low cut (`detect_low_cut_hz`, Off–500 Hz, по умолчанию
  20 Hz): Butterworth 12 dB/окт (`AnalysisFilter`) на сигнале, который слышат
  детектор и измеритель; звук не фильтруется. Заменила фиксированный 120 Hz.
  Окно 1100 px, три главные ручки.
- 0.12.0 — главные ручки Amount (`strength`) и Length (`length`, задаёт Hold и
  Release через `LengthMacro`). Target/Level, Hold/Release, Timing (From Length /
  Custom), Curve и Detect from — в панели Advanced (окно 980×640, открытое — 980×826).
  Старые сессии со сдвинутыми Hold/Release открываются в Custom.
- 0.11.0 — ручки In Gain и Out Gain (±24 dB) под метрами INPUT и OUTPUT.
  `GainStage` в DSP: общий для каналов коэффициент, переход 20 мс в отсчётах,
  результат не зависит от разбиения на блоки. Input — до левелера, Output — после
  Dry/Wet. Средний метр переименован в HIT GAIN.
- Метры читают `LevelTap`: аудиопоток копит peak и энергию в атомиках без выделений,
  редактор забирает и обнуляет их 30 раз в секунду.
- `scripts/package-macos.sh` и `make release-dmg` для подписанного DMG.

## Next

Перенос на Rust, шаг 4 (`feat/rust-detector-meter`): `StreamingDetector`, `HitLevelMeter`,
`DetectionSource`, формула спектрального потока в `beat-event` и эталонные векторы
контракта. Перед ним в C++ разобрать повторное срабатывание детектора на хвосте
(ниже), чтобы не смешивать исправление с переносом.

Найден оракулом, не исправлен: `GainStage` с целью NaN перезапускает рампу в каждом
блоке (`NaN != NaN`), и результат зависит от разбиения на блоки (инвариант 9). В
плагине цель — параметр APVTS и NaN не бывает, но блок обязан это переносить.
Исправить отдельным `fix/`-PR в обеих копиях сразу (считать NaN равным прежней
цели или единице) с тестом; оракул сейчас сравнивает NaN только при одинаковых блоках.

Открыть плагин с `RUST=ON` в DAW: метры, отметки ударов и осциллограф ведут себя как
в 0.15.1, в том числе после остановки транспорта и смены частоты.

Посмотреть 0.15.1 в Standalone или DAW: осциллограф рисует то же, что 0.15.0, без
редких «склеенных» кадров; после остановки или смены частоты хоста картинка очищается.
Проверить огибающую 0.14.0 на реальной записи. На синтетике (затухающая 70 Hz
синусоида, τ 60 мс, удар каждые 250 мс) счётчик показал примерно вдвое больше
ударов, чем было, а огибающая — вторую небольшую ступень после каждого удара:
похоже на повторное срабатывание детектора на хвосте. Это стоит проверить отдельно.
Проверить 0.13.0: на бочке при 20 Hz удары читаются громче и разброс по низу
выравнивается лучше; на снейре с просачиванием бочки Low cut 150–300 Hz убирает
ложные срабатывания от бочки.
Прослушать 0.12.0 в DAW: хватает ли Amount и Length без Advanced, слышно ли,
что меняет Length на хвосте; старый проект открывается в Custom и звучит как раньше.
Из 0.11.0: In Gain меняет срабатывание и цель, Out Gain только
громкость выхода, оба без щелчков при вращении. Также с реальным сигналом: метры INPUT/OUTPUT и GAIN двигаются
вместе с ударами, переключение Auto/Manual меняет слайдер Level, сегменты
сохраняются и автоматизируются, ввод значения по клику на число работает.

## Проверено

- Шаг 3 Rust: `make test RUST=ON` (release) и `make CONFIG=debug test RUST=ON` — 6/6,
  `make test RUST=OFF` — 2/2. Оракул: LengthMacro на 300 010 значениях (сетка 0–1,
  случайные битовые шаблоны, NaN, ±inf), GainStage, AnalysisFilter и DelayLine при
  44,1/48/88,2/96/176,4/192 кГц, 1 и 2 канала, C++ и Rust на разных разбиениях
  (1/127/511/64, 2048, 7/1000/33), смена параметров, reset, отдельные буферы против
  обработки на месте — побитово. Universal (`build/universal`): оракул проходит на arm64
  и на x86_64 под Rosetta. Без `-ffp-contract=off` оракул падал у AnalysisFilter
  (последний бит, например −0.00253548915 против −0.00253548939); DelayLine и
  LengthMacro совпадали и без флага. `make bench` до и после флага — WAV и CSV
  побитово равны (48 кГц моно, 44,1 кГц стерео; стенд не меняет звук). Отдельный
  прогон `StreamingLeveler` (синтетические удары, 44,1–192 кГц, блоки 127/1/511/64):
  выход отличается не больше чем на 1,19·10⁻⁷, около −139 dB от пика, gain — не
  больше 2·10⁻⁶ dB. `no_alloc.rs` расширен на все функции новых блоков. Плагин с Rust в
  DAW не проверялся.
- Шаг 2 Rust: `make test RUST=ON` (release) и `make CONFIG=debug test RUST=ON` — 6/6,
  `make test RUST=OFF` — 2/2. С `ON` тесты `[meter]`, `[telemetry]`, `[scope]` идут по
  C++ и по Rust через C ABI (20 случаев, 146 проверок). Новый стресс-тест осциллографа
  через `copyFrame` (256 Гц, кадр — 512 отсчётов одного значения) и cargo-стресс-тест
  `SnapshotBuffer` на 30 КБ: при чтении общего слота вместо своего оба падают
  (C++ через FFI — 3 из 3, cargo — 1300 рваных копий), с исправным буфером C++ — 20
  из 20 без падений. `tests/no_alloc.rs`: ноль обращений к аллокатору за 400 блоков
  всех функций аудиопотока и редактора, при этом `*_new`/`*_free` счётчик видит.
  `make app RUST=ON`: AU, VST3 и Standalone подписаны Developer ID с Hardened Runtime,
  `codesign --verify --deep --strict` проходит, `otool -L` — только системные
  библиотеки, Rust-символы внутри бандлов. Gatekeeper отклоняет без notarization, как и
  ожидается; DMG удалён, чтобы не путать с 0.15.1. Standalone с Rust запускается и
  работает 6 с без падений. В DAW и со звуком не проверялось.
- Шаг 1 Rust: `make test RUST=ON` (release) и `make CONFIG=debug test RUST=ON` — 6/6:
  C++-тесты с `[rust]` через C ABI, `cargo test`, `clippy -D warnings`, `rustfmt --check`,
  сверка заголовка. `make test RUST=OFF` — 2/2, как в `main`. Universal
  (`build/universal`, плагин и стенд выключены): `lipo -info` — x86_64 и arm64 у
  `libbeat_leveler_ffi.a` и у тестов, 5/5; x86_64-срез под Rosetta проходит `[rust]`
  и `[snapshot]`. Без cbindgen тест заголовка — Skipped, с устаревшим заголовком — падает.
  Повторная сборка без изменений ничего не перелинковывает. Плагин с Rust не собирался и
  не подписывался — это шаг 2.

- 0.15.1: новый `tests/test_snapshot_buffer.cpp` — читатель копирует кадр размером
  `HitScope::Frame` (30 КБ), пока писатель публикует без пауз; копия всегда целая и не
  старее предыдущей. Этот же тест на прежней схеме двух слотов падал в 3 прогонах из 3
  (рваные копии); с тройным буфером — 0 падений в 50 прогонах. ThreadSanitizer эту гонку
  не находил ни до, ни после исправления, поэтому проверка — стресс-тестом.
  `test_hit_scope.cpp`: после `reset()` редактор получает пустой кадр.
  `make test` и `make CONFIG=debug test` — 2/2. Визуально в Standalone и в DAW не проверялось.

- 0.15.0: `make CONFIG=debug test` — 2/2: `test_hit_scope.cpp` проверяет раздельные
  L/R в стерео, (L+R)/2, только L и только R в моно и одну линию на моно-дорожке;
  `test_streaming_contract.cpp` — удар только в левом канале слышен в Left и не слышен
  в Right (и наоборот), а gain при детекции по одному каналу одинаков на обоих; `test_state_migration.cpp`
  — перевод `detect_source`. Скриншоты Standalone в Stereo, Mono и Mono + L с временно
  подмешанными синтетическими ударами (вставка удалена). Кнопка Peak в Advanced на
  скриншоте не проверялась; в DAW не проверялось.
- 0.15.0 Release VST3 установлен в `~/Library/Audio/Plug-Ins/VST3` (ad-hoc подпись).

- 0.14.0: `make CONFIG=debug test` — 2/2, новый `tests/test_gain_envelope.cpp`:
  выход равен задержанному входу × записанный gain на обоих каналах при блоках
  127/1/511 и Dry/Wet 75 %; столбец хранит срез −6 dB и подъём +6 dB; без gain
  столбцы пусты. Скриншот Standalone с временно подмешанными синтетическими ударами
  (вставка удалена до коммита) показывает огибающую. В DAW не проверялось.

- 0.13.0: `make CONFIG=debug test` — 2/2, новый `tests/test_hit_level_meter.cpp`:
  при 20 Hz затухающая синусоида 45/60/80 Hz теряет в weighted RMS меньше 1.5 dB,
  при 120 Hz бочка 50 Hz теряет больше 5 dB, при 500 Hz бочка 60 Hz — больше 20 dB;
  Off пропускает сигнал без изменений; DC убирается; фильтр не зависит от блоков.
  Прежние тесты детектора и левелера проходят с фильтром в тракте анализа.
  Скриншот Standalone с тремя ручками. В DAW не слушалось.

- 0.12.0: `make CONFIG=debug test` — 2/2, включая `test_length_macro.cpp` (границы,
  монотонность, умолчание 120/8 мс, clamp и NaN) и `test_state_migration.cpp`.
  Скриншоты Standalone: свёрнутая и раскрытая панель Advanced. Сохранённое
  состояние Standalone с Hold 156 мс открылось в Custom — миграция сработала.
  Клики по кнопке Advanced и ручкам вживую и звук в DAW не проверены.
- 0.12.0 Release VST3/AU/Standalone собраны; локальный ad-hoc DMG
  `dist/Beat Volumetric 0.12.0 (local).dmg` (без нотаризации, только для этого Mac).

- 0.11.0: `make CONFIG=debug test` — 2/2, включая `tests/test_gain_stage.cpp`:
  0 dB бит-в-бит, достижение цели за 20 мс, монотонный переход, один gain на оба
  канала, независимость от блоков (1 и 127/1/511/64 при смене на общей границе),
  reset без перехода, NaN-цель не даёт NaN. Скриншот Standalone показывает ручки.
  Вращение ручек и звук в DAW не проверены.

- 0.10.0: `make CONFIG=debug test` — 2/2, включая тест `LevelTap` (peak/RMS по
  каналам, одинаковый результат при разбиении блока, сброс при чтении, тишина без
  NaN). Standalone собран на этой машине (AppleClang 17, CMake 4.5.1, Ninja 1.13.2),
  скриншот окна подтверждает раскладку. Без входного сигнала: движение метров,
  клики по сегментам и ввод значений вживую не проверены; в DAW не открывался.
- 0.10.0 Release: VST3/AU/Standalone (arm64) собраны, `codesign --verify --strict`
  проходит. На этой машине нет Developer ID, поэтому `make app` не подходит; DMG
  `dist/Beat Volumetric 0.10.0 (local).dmg` собран вручную с ad-hoc подписью, без
  нотаризации — только для установки на этом Mac. В Reaper ещё не проверен.

- 0.9.0: `make CONFIG=debug test` — 2/2. Тест источника: центральный удар виден во
  всех режимах, чисто противофазный — в Stereo и Peak, но не в Mid. Звук в DAW
  не проверен. Инженер использует плагин на гитаре: убирает резкие всплески от
  отдельных ударов и сохраняет общую динамику (в отличие от компрессора и лимитера).

- 0.8.0: `make CONFIG=debug test` — 2/2, включая тест Mode: Cut loud и Lift quiet
  совпадают с Both, обрезанным по знаку. 0.7.0 в DAW прослушан, работает как задумано.

- 0.7.0: `make CONFIG=debug test` — 2/2, включая тест формы Release (линейная и
  raised-cosine, независимость от блоков). Вид панелей и звук в DAW не проверены.

- Прослушивание инженера на реальной drum-записи до этой правки: в Auto центральная
  ручка Target не влияет на звук, плато 30 мс не слышно, осциллограф входа без
  пары до/после не читается.
- После отделения окна: `make CONFIG=debug test` — 2/2 CTest. Коэффициент
  держится после 30 мс измерения при окне 120 мс, на том же месте равен единице при
  окне 20 мс и возвращается к единице после окна 40 мс. Debug пересобрал AU, VST3
  и Standalone. Повторное прослушивание в DAW ещё не сделано.
- После замены осциллографа: фейдеры Strength/Level, цель Auto на отдельном
  неперетаскиваемом фейдере, история gain change вместо бегущей волны входа.
  Повторное прослушивание в DAW ещё не сделано.
- `make release-dmg` для 0.5.0: Developer ID Application
  Maxim Eliseyev (PK2473XF3P). Notary принял архив бандлов
  `7376927a-2d5b-4f7b-acc1-88f23c1bc63e` и DMG `2d778515-550c-4316-acf1-5c1e4092a8ce`.
  Stapler и Gatekeeper: `source=Notarized Developer ID` для app и DMG.
  Файл `dist/Beat Volumetric 0.5.0.dmg` (9.3 MB). В бандле CFBundleShortVersionString
  0.5.0. В DAW эта сборка ещё не слушалась.
- `make release-dmg` для 0.6.0: осциллограф на два такта. Notary принял
  архив бандлов `e7d46da0-73e0-4395-949d-3209434d7a4e` и DMG
  `58fe452a-0b3d-4527-af15-4a43d5ef3043`. Stapler и Gatekeeper:
  `source=Notarized Developer ID`. Файл `dist/Beat Volumetric 0.6.0.dmg` (9.3 MB).
  В DAW эта сборка ещё не слушалась.

- macOS, AppleClang 21.0.0, CMake 4.1.2, Ninja 1.13.1.
- `make debug`: DSP/Catch2 и интеграционный CLI — 2/2 CTest-прогона.
- `make all bench`: Release, те же 2/2 прогона и пример WAV/CSV.
- Отдельная конфигурация с `BUILD_TESTING=OFF`, `BEAT_LEVELER_BUILD_TOOLS=OFF`
  и `FETCHCONTENT_FULLY_DISCONNECTED=ON` собрала ядро без внешних зависимостей.
- Повторное чтение float32 WAV сохраняет сэмплы точно; отчёт даёт max_abs_error=0.
  Результаты одинаковы при фиксированных и меняющихся размерах блока.
- Проверены ссылки документации, JSON presets и whitespace; аудио и зависимости
  остаются в игнорируемом `build/`.
- После PR 02: Debug CTest 2/2; delay line даёт импульс ровно через заявленные
  отсчёты, одинаковый результат при блоках 1 и 127/511/64, latency 56 мс округляется
  в 2688 отсчётов при 48 kHz и 2470 при 44.1 kHz.
- Реальный материал, DSP левелинга и DAW пока не проверялись: их реализация впереди.
- На ветке PR 03: `make debug` — 2/2 CTest. Синтетический runner при
  48 kHz фиксирует четыре события и четыре завершённых измерения и даёт одинаковый
  результат для блоков `1` и `127,1,511`; противофазный stereo не отменяет события.
- На этой же ветке `make all bench` проходит Release CTest 2/2 и создаёт
  WAV/CSV с четырьмя synthetic `detected_hit`; отдельная `BUILD_TESTING=OFF`,
  `BEAT_LEVELER_BUILD_TOOLS=OFF`, `FETCHCONTENT_FULLY_DISCONNECTED=ON` конфигурация
  собирает новое DSP-ядро без внешних зависимостей.
- После `126f114`: matcher `DetectionMetrics` покрыт synthetic-тестом на matching,
  false positive/negative, timing и level error; `BEAT_LEVELER_REAL_KIT_DIR` в
  текущем окружении не задан, поэтому реальный прогон не запускался.
- На `feat/realtime-gain-leveler`: `make debug` — 2/2 CTest; Debug
  собирает AU, VST3 и Standalone. DSP-тесты проверяют unity с lookahead, общий
  stereo gain и одинаковый результат при блоках `1` и `127,1,511`.
- После исправления UI: `make debug` — 2/2 CTest; Debug-сборка
  пересобирает Editor/Processor и повторно подписывает AU, VST3 и Standalone.
  Визуально необходимо подтвердить новую раскладку в Reaper после повторного
  сканирования/загрузки bundle.
- Release CTest 2/2 и `make all bench` также проходят; `BUILD_TESTING=OFF`,
  `BEAT_LEVELER_BUILD_TOOLS=OFF`, `BEAT_LEVELER_BUILD_PLUGIN=OFF` собирает DSP
  без JUCE. Финальные Debug/Release AU, VST3 и Standalone bundles проходят
  `codesign --verify --deep --strict` после post-build ad-hoc подписи.
- Реальная запись и целевые DAW в этом окружении не проверялись; development IDs
  и code signing не являются релизными.
- Packaging-путь проверен синтаксически и на отсутствии credentials: текущий
  Keychain не содержит `Developer ID Application`, поэтому реальный signing,
  notarization и DMG не запускались.

## Resume

1. Прослушать 0.10.0 в DAW (см. Next), затем собрать DMG 0.10.0 для инженера.
   Сравнить Strength 50% и 100%, Hold 40/120 мс, Release 8/60 мс, Linear/Curved.
2. Получить Developer ID Application, Team ID и app-specific password; сохранить
   credentials профилем `beat-volumetric`, затем проверить `make app` и
   `make release-dmg` на отдельном Mac.
3. Проверить отдельными проходами `mix=0`, `strength=0`, ручную цель и Auto; сохранить
   исходник/обработанный bounce вне git и отметить PDC/первые 56 мс.
4. Перенести `feat/real-kit-manifest` на свежий `main`: CSV-manifest размеченного
   набора через `BEAT_LEVELER_REAL_KIT_DIR`, matcher и отчёт precision/recall.
5. Только после baseline решать по weighted high-pass, плотным пассажам и переходить
   к полноценному PR 05.

## Открыто

Рабочее имя и идентификаторы плагина, лицензия проекта, поддерживаемые версии ОС,
совместное распространение DSP, допустимые комбинации latency/measurement window.
Они распределены по этапам в плане и не блокируют создание каркаса.
