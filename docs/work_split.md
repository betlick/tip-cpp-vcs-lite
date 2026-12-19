# q_colds · работа в двух ветках

Общая база — `829e448`. Патчи применяются в чистых копиях проекта на этой
ревизии. В общей рабочей папке с готовыми правками повторно применять их
не нужно. Перед фиксацией каждый участник проверяет свою часть и результат
тестов. Наборы файлов разделены, порядок объединения произвольный.

## Гугуев Николай Сергеевич · macOS

**Ветка** `feature/macos-history`

- Сверить SRS с реализацией, включая UML и критерии приёмки. Объяснить
  отличие HEAD от latest и правило выбора родителя.
- Проверить обработку JSON и повреждённой цепочки в MetadataStore и Repository.
  Показать тесты history, metadata_errors, state_errors и rollback.
- Повторить замеры Release на SSD и записать результаты в verification.md.

```sh
git switch -c feature/macos-history 829e448
git apply --check ../q_colds-macos.patch
git apply ../q_colds-macos.patch
cmake -S . -B build-mac -DCMAKE_BUILD_TYPE=Release
cmake --build build-mac --parallel
ctest --test-dir build-mac --output-on-failure --no-tests=error
ctest --test-dir build-mac -R 'history|metadata_errors|state_errors|rollback' -V
cmake --install build-mac --config Release --prefix install-mac
python3 tests/benchmark.py install-mac/bin/vcslite
```

В этой части находятся PDF, docs/architecture.md, docs/contracts.md,
docs/verification.md, заголовок MetadataStore, src/json.hpp, src/metadata_store.cpp,
src/repository.cpp, tests/CMakeLists.txt, tests/check_core.cpp,
tests/test_support.hpp, tests/check_file_store.cpp и tests/benchmark.py.

## Поликарпов Евгений Юрьевич · Windows

**Ветка** `feature/windows-ci`

- Проверить матрицу GitHub Actions, отчёты CTest и выпуск архивов Release.
  Объяснить условия отказа задания и отдельную проверку покрытия.
- Собрать обе конфигурации MSVC. Продемонстрировать тест установки и
  windows_recovery с блокировкой state.json, блокировкой рабочего файла и junction.
- Запустить полный сценарий PowerShell на SSD. Записать версию Windows, MSVC,
  CMake, число пройденных проверок, возможные SKIP и таблицу времени в отдельный
  файл docs/verification-windows.md после фактического запуска.

```powershell
git switch -c feature/windows-ci 829e448
git apply --check ../q_colds-windows.patch
git apply ../q_colds-windows.patch
cmake -S . -B build-msvc -A x64
cmake --build build-msvc --config Debug --parallel
ctest --test-dir build-msvc -C Debug --output-on-failure --no-tests=error
cmake --build build-msvc --config Release --parallel
ctest --test-dir build-msvc -C Release --output-on-failure --no-tests=error
ctest --test-dir build-msvc -C Release -R 'windows_recovery|installed_cli|file_store_checks' -V
cmake --install build-msvc --config Release --prefix install-msvc
powershell -NoProfile -File tests/check_windows_acceptance.ps1 -Executable install-msvc/bin/vcslite.exe
```

В этой части находятся .github/workflows/ci.yml, scripts/coverage.sh,
корневой CMakeLists.txt, tests/acceptance/, tests/check_windows_acceptance.ps1,
README.md, docs/file_store.md, docs/testing.md и этот план.

## Совместная проверка

В чистой копии до объединения ветка macOS добавляет семь сценариев к семи
исходным. Ветка Windows добавляет установку на обеих ОС и windows_recovery
на Windows. После объединения ожидается 15 тестов на каждой целевой ОС
при стандартных параметрах. Проверить отсутствие пропусков в журнале.

После публикации workflow проверить шесть сборок, два задания Clang,
скачать отчёты и запустить программу из архива своей ОС. Для защиты сохранить
ссылку на успешный запуск именно объединённой версии и идентификатор коммита.
