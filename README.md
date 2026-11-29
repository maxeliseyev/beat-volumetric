# Beat Volumetric

Реальновременный плагин для выравнивания громкости отдельных ударов барабана.
Сайд-проект [Beat Equalizer](https://github.com/maxeliseyev/beat-equalizer): общие наработки по
детекции, отдельный продукт и независимый цикл выпуска.

**Статус: начат PR 04.** Есть C++20/CMake-каркас, автономное потоковое DSP-ядро
с детекцией, измерением и базовым gain-law, а также development-плагин AU/VST3/
Standalone. Плагин уже обрабатывает mono/stereo с lookahead 56 мс; прослушивание
на реальных записях и host-проверка ещё впереди.
Beat Volumetric — рабочее название; имя репозитория — `beat-volumetric`.

## Идея

Каждому найденному удару назначается коэффициент усиления. На защищённом участке
удара он постоянен, чтобы сохранить атаку и тело. Сила воздействия позволяет убрать
случайный разброс громкости, оставляя музыкальную динамику и гост-ноты.

Основные элементы интерфейса — две ручки: **Amount** (насколько удары тянутся
к середине недавних ударов), **Length** (от одной атаки до всего удара; задаёт
Hold и Release вместе) и **Detect low cut** (0–500 Hz: срез низа для детектора и
измерителя, сам звук не фильтруется), рядом **Mode** (Both / Cut loud / Lift quiet) и
**Dry/Wet**. Остальное — **Target** и **Level**, **Hold**, **Release**, форма
возврата, **Timing** (From Length / Custom) и кнопка **Peak** — в раскрывающейся
панели Advanced. В шапке — **Stereo / Mono**: как плагин меряет удары и сколько
линий (L и R или одна) рисует осциллограф. В Mono рядом появляется выбор канала
стерео-входа: **L**, **R** или **L+R**. По краям — метры INPUT и OUTPUT (peak/RMS, удержание пика
сбрасывается кликом), под ними ручки **In Gain** и **Out Gain** (±24 dB): вход до
левелера и выход после него. Между ними метр HIT GAIN текущего удара. Прибор — два
такта осциллографа: сверху вход, снизу выход. Внизу — число ударов, пик и разброс.
Почему ручек две — [решение 0001](docs/decisions/0001-amount-and-length.md).

## План первой версии

- Детекция ударов с адаптивным порогом, низкочастотной веткой и отсевом просачивания.
- Измерение уровня: пик, RMS, частотно-взвешенная энергия.
- Адаптивная или фиксированная цель, отдельная сила подъёма и ослабления.
- Плавная защита гост-нот, пределы усиления, окно возврата к единичному усилению.
- Внешний sidechain для подавления ложных событий.
- Визуализация, показатель разброса уровней, прослушивание разницы, пресеты и MIDI out.
- Mono и stereo с общим коэффициентом для левого и правого каналов.

Целевые форматы — VST3 и AU на macOS. Standalone нужен как стенд разработки.
CLAP — отдельная задача после проверки основных форматов; Windows — следующий
этап поддержки. Связывание микрофонов между инстансами запланировано на 1.1.

## Ограничения

Плагину нужен lookahead и компенсация задержки хостом. Исходный ориентир — 20 мс,
но окончательная задержка зависит от окна измерения и подтверждения события.
Допустимые сочетания параметров будут определены на прототипе.

Подъём усиливает весь сигнал дорожки, включая просачивание и шум. Огибающая
сохраняется на участке постоянного усиления; переходы и возврат к единице меняют
её, а плотные раскаты требуют более мягкого воздействия. Детектор может ошибаться.

Ручное редактирование ударов, ARA, замена сэмплами и спектральная обработка
не входят в первую версию.

## Разработка

Нужны CMake ≥ 3.22, Ninja, Git, компилятор C++20 и Rust через rustup (см.
[Rust](#rust)). На macOS — Xcode Command Line Tools. JUCE **8.0.15** и Catch2
**v3.8.1** загружаются через FetchContent при первой конфигурации; нужен доступ к
GitHub. Версии закреплены в `cmake/Dependencies.cmake`.

```bash
make                 # Release: ядро, стенд и тесты
make debug           # Debug: то же
make test            # Release-тесты с предварительной сборкой
make CONFIG=debug test
make bench           # синтетический WAV и CSV в новой папке build/release/bench/
```

Makefile — обёртка над `cmake --preset debug|release`, `cmake --build --preset ...`
и `ctest --preset ...`. Артефакты находятся в `build/debug` и `build/release`.
Версия проекта берётся из [VERSION](VERSION), изменения — в [CHANGELOG.md](CHANGELOG.md).

Подпись и раздача macOS описаны в [docs/packaging-macos.md](docs/packaging-macos.md):
`make app` делает подписанный DMG для локальной проверки, а `make release-dmg`
добавляет notarization и stapling для передачи на другой Mac. Для этого нужен
`Developer ID Application`, Team ID и сохранённый профиль `notarytool`.

### Rust

Ядро переносится на Rust ([решение 0002](docs/decisions/0002-rust-core.md), шаги — в
[плане](docs/plan.md#перенос-ядра-на-rust)). Пока перенос идёт, Rust включается опцией
`BEAT_LEVELER_RUST`; по умолчанию она `OFF` и станет `ON` на шаге 6. С `ON` весь
аудиопоток плагина идёт через Rust: левелер (анализ, детектор, измеритель, lookahead и
gain), In/Out Gain, пересчёт Length в Hold и Release и телеметрия редактора (метры,
отметки ударов, осциллограф). Файловый стенд `tools/` с `ON` тоже берёт анализатор из
Rust. Редактор и JUCE-адаптер остаются на C++.

**Rust нужен каждому разработчику.** PR, которые меняют `rust/`, `src/plugin/`,
`tests/` или CMake, проверяются с обоими значениями опции. Установка — один раз:

```bash
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh   # rustup, см. https://rustup.rs
cd rust && rustup toolchain install   # из rust-toolchain.toml: 1.100.0, clippy, rustfmt, arm64 и x86_64
cargo --version                       # в rust/ должно быть cargo 1.100.0
```

Нужен именно rustup: `brew install rust` ставит один компилятор, без
`rust-toolchain.toml` и без второго macOS-таргета (через Homebrew — `brew install
rustup`, затем `rustup-init`). CMake ищет cargo в `PATH` и в `~/.cargo/bin`. Если
cargo сообщает, что toolchain 1.100.0 не установлен, повторить `rustup toolchain
install` в `rust/`; после смены версии в `rust-toolchain.toml` — тоже.

```bash
make test RUST=ON    # cargo build, C++-тесты обеих реализаций, cargo test, clippy, rustfmt, заголовок
make test RUST=OFF   # вернуть C++; без RUST= остаётся то, что настроено в build/
make CONFIG=debug test RUST=ON
make app RUST=ON     # подписанный плагин с Rust (Rust линкуется статически)
make rust-header     # перегенерировать rust/beat-leveler-ffi/include/beat_leveler_ffi.h
```

С `RUST=ON` тесты перенесённых блоков (`[meter]`, `[telemetry]`, `[scope]`, `[gain]`,
`[filter]`, `[delay]`, `[length]`, `[detector]`, `[contract]`, `[leveler]`) идут дважды: по C++-классу и по Rust-порту через C
ABI. Оракул (`tests/test_rust_oracle.cpp`, тег `[oracle]`) прогоняет одинаковую
синтетику через обе реализации при 44,1–192 кГц и разном разбиении на блоки и
требует побитового совпадения. Поэтому `beat_leveler_dsp` собирается с
`-ffp-contract=off`: иначе Clang сливает `a*b + c` в FMA, а Rust так не делает.
Отдельно cargo проверяет, что функции аудиопотока не обращаются к аллокатору
(`rust/beat-leveler-ffi/tests/no_alloc.rs`), а стресс-тесты — что редактор не получает
рваный кадр.

Заголовок C ABI генерирует cbindgen 0.29.4 из `beat-leveler-ffi` и типов
`beat-leveler-core` и `beat-event`. После правки публичных функций или `#[repr(C)]`-типов выполнить
`make rust-header` и закоммитить заголовок. Первый запуск ставит cbindgen в
`build/tools`; тест `beat_leveler_rust_header` сверяет заголовок в git с кодом, без
cbindgen он помечается Skipped. Правила Rust-кода (`no_std` без `alloc`, без `unwrap`
и `panic!`, clippy и rustfmt) — в [AGENTS.md](AGENTS.md). Universal binary:

```bash
cmake -S . -B build/universal -G Ninja -DCMAKE_BUILD_TYPE=Release -DBEAT_LEVELER_RUST=ON \
  "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
```

### Только ядро

Только ядро, без JUCE, Catch2 и сетевых загрузок:

```bash
cmake -S . -B build/dsp-only -G Ninja \
  -DBUILD_TESTING=OFF -DBEAT_LEVELER_BUILD_TOOLS=OFF -DBEAT_LEVELER_BUILD_PLUGIN=OFF
cmake --build build/dsp-only
```

Если оставить `BUILD_TESTING=ON`, будут собраны Catch2 и DSP-тесты без JUCE.
DSP-библиотека не зависит от GUI или файловых форматов. При включённом по умолчанию
`BEAT_LEVELER_BUILD_PLUGIN=ON` JUCE также собирает development-артефакты:

```text
build/debug/src/plugin/BeatVolumetric_artefacts/Debug/VST3/BeatVolumetricDev.vst3
build/debug/src/plugin/BeatVolumetric_artefacts/Debug/AU/BeatVolumetricDev.component
build/debug/src/plugin/BeatVolumetric_artefacts/Debug/Standalone/BeatVolumetricDev.app
```

Raw VST3/AU из `build/` остаются ad-hoc development bundles; для передачи на
другой Mac использовать только DMG из `make app` или `make release-dmg`. В Reaper/Logic нужно проверить PDC около 56 мс,
начальный нулевой участок из-за lookahead, Strength, Level, окно 40 и 120 мс, Auto/Manual и Dry/Wet.
Защита от клиппинга не добавлена: максимум подъёма сейчас +6 dB, поэтому запас
по уровню на исходной дорожке обязателен.

## Файловый стенд

После `make debug`:

```bash
build/debug/tools/beat_leveler_runner --synthetic --channels 2 --sample-rate 48000 \
  --blocks 127,1,511 --output build/example/synthetic.wav --report build/example/synthetic.csv

build/debug/tools/beat_leveler_runner --input /path/to/drums.wav \
  --blocks 256 --output build/example/processed.wav --report build/example/processed.csv
```

`--blocks` — повторяемая последовательность размеров; последний блок укорачивается
по длине файла. Стенд читает mono/stereo WAV, сохраняет sample rate (8000–192000 Hz)
и пишет float32 WAV. Исходный файл и результаты предыдущих запусков не перезаписывает:
для повторного ручного запуска выбрать новые пути. `make bench` делает это автоматически.
Стенд хранит файл целиком в памяти; это инструмент проверки, не потоковый файловый плеер.

Синтетика содержит четыре затухающих удара на 0.1/0.5/0.9/1.3 секунды с пиками
−24/−12/−30/−6 dBFS. В stereo правый канал равен −0.5 × левый. Это проверочная
фикстура с известными onset, а не модель качества реальной записи.

CSV содержит summary по каналам, а для синтетики — строки `known_hit` с эталонными
позициями и пиками. Строки `detected_hit` содержат timestamp, confidence и
weighted RMS потокового детектора; они появляются и для произвольного файла.
Пики, RMS и максимальная ошибка измеряются по входу и повторно прочитанному выходному
WAV. Silence floor отчёта — −240 dBFS; аудио остаётся нулевым.

Тесты проверяют mono/stereo, in-place и отдельные буферы, пять sample rate,
блоки 1…2048, меняющееся разбиение, противофазное stereo, эталонные onset/levels,
WAV round-trip и защиту существующих файлов. Реальное качество детектора и
левелинга этим ещё не проверяются.

## Документация

| Документ | Назначение |
|---|---|
| [AGENTS.md](AGENTS.md) | Правила разработки и DSP-инварианты |
| [docs/plan.md](docs/plan.md) | Архитектура, этапы, проверки и открытые решения |
| [docs/status.md](docs/status.md) | Где остановились и следующий шаг |
| [docs/packaging-macos.md](docs/packaging-macos.md) | Подпись, notarization и раздача macOS |
| [contract/onset-vectors](contract/onset-vectors/README.md) | Эталонные векторы контракта онсетов с Beat Equalizer |
| [drum-leveler-project.md](drum-leveler-project.md) | Исходная идея продукта |

Связь с Beat Equalizer не должна требовать соседнего checkout для сборки.
Переиспользование детектора сначала проходит аудит: существующий файловый анализ
нельзя напрямую вызывать из аудиопотока. Подробности — в плане.

Лицензия этого проекта пока не выбрана. Выбор лицензии и проверка условий
зависимостей входят в подготовку первой внешней сборки.
