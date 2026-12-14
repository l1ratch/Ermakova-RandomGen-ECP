# run_demo.ps1 - запуск модели электронных торгов на одном компьютере.
#
# Поднимает сервер, окно организатора и три окна участников. Каждый участник
# занимает свой локальный адрес 127.0.0.2/3/4/5, поэтому сервер видит
# разных IP - как четыре устройства в локальной сети.
param(
    [switch]$NoCoreTemp
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build'

$server = Join-Path $build 'auction_server.exe'
$organizer = Join-Path $build 'auction_organizer.exe'
$participant = Join-Path $build 'auction_participant.exe'

foreach ($exe in @($server, $organizer, $participant)) {
    if (-not (Test-Path $exe)) {
        throw "Не найден $exe. Соберите проект: cmake -S . -B build; cmake --build build"
    }
}

Get-Process auction_server, auction_organizer, auction_participant -ErrorAction SilentlyContinue |
    Stop-Process -Force
Start-Sleep -Milliseconds 500

if (-not $NoCoreTemp) {
    $coreTemp = Join-Path $root 'tools\CoreTemp\Core Temp.exe'
    if (Test-Path $coreTemp) {
        $running = Get-Process 'Core Temp' -ErrorAction SilentlyContinue
        if (-not $running) {
            Write-Host 'Запускаю Core Temp (может потребоваться подтверждение администратора)...'
            try {
                Start-Process $coreTemp
                Start-Sleep -Seconds 3
            } catch {
                Write-Host 'Core Temp не удалось запустить автоматически:'
                Write-Host 'запустите tools\CoreTemp\Core Temp.exe вручную от администратора.'
            }
        }
    } else {
        Write-Host 'Core Temp не найдена: ключи будут выработаны от программного seed.'
    }
}

Start-Process -FilePath $server -WorkingDirectory $build
Start-Sleep -Seconds 1
Start-Process -FilePath $organizer -WorkingDirectory $build -ArgumentList @('--bind', '127.0.0.2', '--server', '127.0.0.1:5050')
Start-Sleep -Seconds 2

$participants = @(
    @{ Id = 'P1'; Bind = '127.0.0.3'; Bid = '850'; Role = 'честный победитель' },
    @{ Id = 'P2'; Bind = '127.0.0.4'; Bid = '640'; Role = 'честный проигравший' },
    @{ Id = 'P3'; Bind = '127.0.0.5'; Bid = '730'; Role = 'нарушитель (атаки 1 и 2)' }
)

foreach ($p in $participants) {
    Start-Process -FilePath $participant -WorkingDirectory $build -ArgumentList @(
        '--id', $p.Id, '--bind', $p.Bind, '--server', '127.0.0.1:5050'
    )
    Start-Sleep -Milliseconds 800
    Write-Host ("Запущен {0} на {1} - {2}" -f $p.Id, $p.Bind, $p.Role)
}

Write-Host ''
Write-Host 'Окна открыты. Порядок демонстрации:'
Write-Host '  1. ОТ: «2. Сгенерировать ключи» -> «3. Опубликовать правила».'
Write-Host '  2. УТ: «Сгенерировать число и ключи ГОСТ» -> «Зарегистрироваться».'
Write-Host '  3. ОТ: «4. К аутентификации» (16 + 16 раундов FFS).'
Write-Host '  4. ОТ: «5. Открыть приём».'
Write-Host '  5. УТ: ввести ставку 850 / 640 / 730, «Отправить заявку».'
Write-Host '  6. ОТ: «6. Закрыть приём» -> «7. Опубликовать итоги».'
Write-Host '  7. Все УТ: проверка итогов запускается автоматически.'
Write-Host ''
Write-Host 'В каждом окне над кнопками есть строка «Шаг N...» - она подсказывает,'
Write-Host 'что нажимать сейчас; кнопки следующих шагов неактивны.'
Write-Host ''
Write-Host 'Атаки (блок справа в окне участника):'
Write-Host '  Атака 1 - «Атака 1: посторонний» (HACKER с 127.0.0.9).'
Write-Host '  Атака 2 - «Атака 2: подменить заявку» в фазе приёма.'
Write-Host '  Атака 3 - в окне ОТ «Атака 3: подменить итог» (участники увидят s^e != f).'
