# Приёмка VCS Lite

Сценарии соответствуют разделам 8 и 9 [спецификации](../VCS_Lite_SRS.pdf).
Команды выполняются из корня проекта после [сборки](../README.md).
Для Visual Studio укажите конфигурацию через `-C Debug` или `-C Release`.

```sh
ctest --test-dir build -C Debug -N
ctest --test-dir build -C Debug --output-on-failure --no-tests=error
ctest --test-dir build -C Debug -L unit -V
ctest --test-dir build -C Debug -L integration -V
ctest --test-dir build -C Debug -L acceptance -V
```

В объединённой версии при стандартной установке регистрируется 15 тестов
на каждой ОС. В Windows вместо POSIX-теста `rollback` запускается
`windows_recovery`. При исключении тестов через `BUILD_TESTING=OFF`
компилируются только приложение и библиотеки.

## Связь требований с тестами

| Сценарий | Входные данные и ожидаемый результат | Проверки |
| --- | --- | --- |
| AT-01 · FR-01 | Вне репозитория log и status возвращают 1. Повторный init сохраняет state.json | repository_metadata_smoke, repository_smoke |
| AT-02 · FR-02 | Пустой и двоичный файлы, кириллица, пробелы, кавычки. Байты и сообщение сохраняются. Допустим пустой первый коммит. Дубликат и пробельная строка отклоняются | file_store_checks, repository_files, cli_argument_matrix, history |
| AT-03 · FR-03, FR-04 | При совпадении размера и времени изменение байтов обнаруживается. Добавление и удаление различаются. Журнал выдаёт новые версии первыми | file_store_checks, cli_output |
| AT-04 · FR-05 | Восстановление возвращает прежние байты, удаляет новые файлы и обрабатывает замену файла каталогом в обе стороны | file_store_checks, repository_smoke |
| AT-05 · FR-05, FR-07 | Несохранённые правки блокируют checkout. Неизвестный и некорректный ID даже с --force сохраняют файлы и HEAD | repository_files, history, cli_output |
| AT-06 · FR-06 | На старом HEAD коммит отклоняется. После возврата создаётся 000003 с родителем 000002. Пропавший родитель обнаруживается | history, state_errors, metadata_errors |
| AT-07 · FR-07, FR-08 | Отклоняются битый JSON, некорректная дата, подмена ID, опасные пути, ссылки, лишние и отсутствующие файлы. Состояние сохраняется | json_strings, json_errors, metadata_errors, repository_files, file_store_checks, windows_recovery |
| AT-08 · NFR-02–06 | Проверяются границы 1000/1001 файлов и 100000000/100000001 байт, справка, коды 0/1/2, отказ записи HEAD и сохранность копии. Девять замеров выполняются отдельно | file_store_checks, cli_help, cli_invalid_command, cli_argument_matrix, rollback или windows_recovery, замеры ниже |
| AT-09 · FR-05, FR-06 | При --force предупреждение идёт в stderr, реальный путь копии в stdout. Копия содержит правки и новые файлы, исключает удалённые | repository_files, cli_output, history |
| AT-10 · NFR-01, NFR-06, NFR-07 | Чистая сборка, установка в путь с пробелами, запуск через PATH, справка, все пять команд, возврат к mode=dev, удаление установки с сохранением данных | матрица CI, installed_cli |

Файловые тесты создают отдельные рабочие каталоги. Проверки C++ действуют
и в Release. На POSIX тест отката временно ограничивает запись только в
собственном тестовом хранилище. Процесс с обходом прав получит SKIP.
На Windows для `windows_recovery` нужен PowerShell. Если ОС не разрешает
создавать символические ссылки, `file_store_checks` пишет SKIP в журнал
для соответствующих подслучаев. Их нужно повторить с доступом к созданию
ссылок. Junction проверяется отдельно.

## Производительность на локальном SSD

Используйте Release и не менее 1 ГБ свободного места для временных данных.
Сценарий создаёт 1000 файлов по 100 000 байт и базовую версию, трижды
меняет один байт и измеряет status и commit. Затем восстанавливает версии
000002–000004 с проверкой байтов и чистого статуса. Лимит каждой команды
составляет 10 секунд. Зафиксируйте все девять значений, CPU, ОЗУ, SSD и ОС.
Время на общедоступном сервере CI не подтверждает этот норматив.

На macOS нужен Python 3.8+ только для дополнительного замера.

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel
cmake --install build-release --config Release --prefix install
python3 tests/benchmark.py install/bin/vcslite
```

На Windows укажите путь к установленной Release-версии. Без параметра
`-SkipBenchmark` скрипт также выполняет замеры.

```powershell
cmake --build build --config Release
cmake --install build --config Release --prefix install
powershell -NoProfile -File tests/check_windows_acceptance.ps1 -Executable install/bin/vcslite.exe
```

## Отчёты CI и воспроизведение ошибок

[Workflow CI](../.github/workflows/ci.yml) проверяет каждую конфигурацию
независимо. Предупреждение компилятора, ошибка сборки, пустой набор CTest,
падение теста, ошибка санитайзера или недостаточное покрытие завершают
соответствующее задание с ошибкой. Откройте лог упавшего шага и артефакт
с именем ОС и конфигурации. В `LastTest.log` есть команда и вывод процесса.
Для повтора одного сценария используйте, например,
`ctest --test-dir build -C Debug -R '^installed_cli$' -V`.

Локальный отчёт покрытия включает код из src и include. Нужны CMake и CTest
3.21+, Clang, llvm-profdata и llvm-cov одной версии. В Linux с инструментами
в PATH запустите `bash scripts/coverage.sh`. В macOS выполните следующее.

```sh
LLVM_PROFDATA="$(xcrun -f llvm-profdata)" LLVM_COV="$(xcrun -f llvm-cov)" bash scripts/coverage.sh
```

Откройте `build-coverage/html/index.html` или `build-coverage/coverage.txt`.
Порог в 80% строк выбран командой как условие CI. Он не заменяет проверку
сценариев приёмки. Результаты отдельных запусков приведены в
[протоколе](verification.md).
