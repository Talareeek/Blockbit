# Wymagania budowalności projektu C++ pod Emscripten

Ten dokument opisuje, co musi spełniać dowolny projekt C++, aby dało się go skompilować do WebAssembly/JS za pomocą Emscripten (`emcc`/`em++`).

## 1. Narzędzia i środowisko

- Zainstalowany i aktywowany **emsdk** (Emscripten SDK), np.:
  ```
  git clone https://github.com/emscripten-core/emsdk.git
  cd emsdk
  ./emsdk install latest
  ./emsdk activate latest
  source ./emsdk_env.sh
  ```
- Dostępne w PATH komendy `emcc`, `em++`, `emcmake`, `emmake`, `emar`, `emranlib`.
- Zgodna wersja CMake (jeśli projekt używa CMake) oraz Ninja/Make.
- Python 3 (wymagany wewnętrznie przez część narzędzi emsdk).

## 2. System budowania

- Projekt powinien mieć w pełni zautomatyzowany build (CMake, Makefile lub skrypt), bez kroków wymagających ręcznej ingerencji — Emscripten podmienia kompilator, nie logikę builda.
- Zalecane użycie CMake z toolchainem Emscriptena:
  ```
  emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release
  cmake --build build-wasm
  ```
  lub dla Makefile:
  ```
  emmake make
  ```
- Brak twardego zakodowania ścieżek kompilatora (np. `g++`, `cl.exe`) w skryptach budowania — kompilator musi być wymienny (zmienna `CC`/`CXX` lub toolchain file).
- Brak zależności od narzędzi specyficznych dla platformy natywnej (np. `windres`, MSVC-only flagi, `/MD`, `/EHsc` bez alternatywy).

## 3. Zależności zewnętrzne (biblioteki)

- Wszystkie zależności muszą być albo:
  - **header-only**, albo
  - dostępne jako **port Emscriptena** (`-sUSE_SDL=2`, `-sUSE_ZLIB=1`, `-sUSE_LIBPNG=1`, `-sUSE_FREETYPE=1`, `-sUSE_VORBIS=1`, `-sUSE_OGG=1`, itd. — pełna lista w `emcc --help` / dokumentacji portów), albo
  - skompilowane ręcznie z Emscriptenem jako statyczne biblioteki `.a` (nie `.so`/`.dll` — **brak dynamicznego linkowania systemowego**, WASM nie wspiera natywnych bibliotek współdzielonych w standardowym modelu).
- Żadna zależność nie może polegać na:
  - wątkach systemowych w stylu natywnym bez flagi `-pthread` (Emscripten wspiera wątki przez `-pthread` + SharedArrayBuffer, ale wymaga to specjalnej konfiguracji serwera — nagłówki COOP/COEP).
  - bezpośrednim dostępie do plików systemowych, gniazd sieciowych BSD (poza WebSocket/emulacją), czy GPU przez OpenGL desktopowy (trzeba używać WebGL/OpenGL ES przez `-sUSE_WEBGL2=1` / `-sFULL_ES3=1`).
  - natywnych bibliotek okienkowania (Win32 API, X11, Cocoa) — muszą być zastąpione warstwą abstrakcji (np. SDL2, GLFW z emscripten backend).
- Biblioteki C++ używające RTTI, wyjątków czy `std::thread` muszą być kompilowane ze spójnymi flagami (patrz pkt 5).

## 4. Struktura kodu

- Brak kodu asemblera inline specyficznego dla x86/ARM (Emscripten kompiluje do WASM, więc inline asm jest niewspierany lub wymaga przepisania).
- Brak bezpośrednich wywołań syscalli systemowych (np. `fork()`, `mmap` ze specyficznymi flagami, `pthread_kill`, operacje na urządzeniach).
- System plików: kod zakładający pełny dostęp do dysku musi liczyć się z wirtualnym FS Emscriptena (MEMFS/IDBFS/NODEFS) — pliki trzeba "wgrać" przez `--preload-file` lub `--embed-file`, albo użyć Fetch API/IndexedDB dla danych runtime.
- Punkt wejścia: jeśli jest to aplikacja z pętlą główną (`while(running) { ... }`), pętla musi zostać przepisana na `emscripten_set_main_loop()` (lub `emscripten_set_main_loop_arg`), ponieważ przeglądarka nie pozwala na blokującą pętlę w głównym wątku.
- Kod zależny od `argc`/`argv` z systemu operacyjnego musi mieć wartości domyślne/emulowane.
- Endianness i rozmiary typów: WASM jest little-endian, 32-bit domyślnie (chyba że `-sMEMORY64=1`) — kod zakładający 64-bitowe wskaźniki wprost może wymagać poprawek.

## 5. Flagi kompilacji i linkowania

Typowe flagi wymagane/zalecane dla projektu C++ pod Emscripten:

- `-sWASM=1` — generowanie WebAssembly (domyślne w nowszych wersjach).
- `-sALLOW_MEMORY_GROWTH=1` — jeśli rozmiar pamięci nie jest znany z góry.
- `-sUSE_SDL=2`, `-sUSE_GLFW=3` itp. — jeśli używane są odpowiednie biblioteki.
- `-sEXPORTED_FUNCTIONS` / `-sEXPORTED_RUNTIME_METHODS` — jeśli JS musi wołać funkcje C++ (np. `ccall`/`cwrap`).
- `-fexceptions` / `-sDISABLE_EXCEPTION_CATCHING=0` — jeśli projekt używa wyjątków C++ (domyślnie wyłączone dla wydajności).
- `-pthread` + `-sSHARED_MEMORY=1` — jeśli projekt używa wielowątkowości (wymaga też nagłówków COOP/COEP na serwerze hostującym stronę).
- `-O2`/`-O3` dla release, `-O0 -g` dla debugowania (z `-gsource-map` dla map źródeł w devtoolsach).
- `--preload-file <ścieżka>` — dla zasobów (tekstury, dźwięki, dane), które trafiają do wirtualnego FS.
- `-sMODULARIZE=1 -sEXPORT_NAME="..."` — jeśli moduł ma być osadzony w większej aplikacji JS/web.

Flagi muszą być spójne pomiędzy wszystkimi jednostkami kompilacji i linkowanym kodem bibliotek (szczególnie `-fexceptions`, `-pthread`, poziom standardu C++).

## 6. Standard C++ i kompilator

- Emscripten używa frontendu Clang, więc kod musi być zgodny ze standardem Clang/LLVM (zwykle to, co kompiluje się pod Clang na Linuxie, kompiluje się i tu).
- Należy unikać rozszerzeń specyficznych dla MSVC (`__declspec`, `#pragma` specyficzne dla MSVC) bez odpowiednich `#ifdef`.
- Standard C++ musi być jawnie ustawiony i spójny (`-std=c++17`/`c++20` itd.) we wszystkich modułach.

## 7. Wyjście i uruchomienie

- Build generuje `.js` (loader) + `.wasm` (+ opcjonalnie `.data` dla zasobów) + ewentualnie `.html` (jeśli `-o plik.html`).
- Aplikacja musi być serwowana przez HTTP(S) (nie `file://`) — przeglądarki blokują `fetch`/`XHR` do lokalnych plików WASM z protokołu `file://`.
- Jeśli używane są wątki lub niektóre nowsze API, serwer musi wysyłać nagłówki `Cross-Origin-Opener-Policy: same-origin` i `Cross-Origin-Embedder-Policy: require-corp`.

## 8. Testowanie build-a

Minimalny test działania: projekt powinien dać się zbudować komendą analogiczną do:

```
emcmake cmake -B build-wasm .
cmake --build build-wasm
emrun build-wasm/index.html   # lub serwowanie przez python -m http.server
```

bez błędów linkera o brakujących symbolach systemowych (POSIX-only), bez błędów o nieobsługiwanych instrukcjach SIMD/asm oraz bez ostrzeżeń o niezgodności flag między jednostkami kompilacji.
