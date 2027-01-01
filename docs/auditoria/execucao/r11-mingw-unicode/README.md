# R11 — cliente checked Unicode MinGW

## Escopo

Verifica a configuração e o link do alvo `cpu_checked_dll_client`, cujo ponto
de entrada é `wmain`. Não executa o cliente: seriam necessários uma DLL checked
compatível e um firmware de campanha.

## Execução

- Plataforma: Windows, MSYS2 UCRT64, GCC 16.2.0.
- Configuração nova: CMake `MinGW Makefiles`, diretório fora do checkout.
- Alvo: `cpu_checked_dll_client`.
- Resultado: configuração concluída, objeto compilado e executável linkado.
- Linha de link gerada contém `gcc.exe -municode`.
- SHA-256 de `cpu_checked_dll_client.exe`:
  `7e58266313a67cc9bc26ecc75f3556187eacdd9772bb0566eed7ef4ccb1b40052`.

Comandos equivalentes em PowerShell, ajustando `TEMP` se necessário:

```powershell
$toolRoot = 'C:\SourceCode\tools\msys64'
$env:PATH = "$toolRoot\ucrt64\bin;$toolRoot\usr\bin;$env:PATH"
$auditBuild = Join-Path $env:TEMP ('lqemu-a01-' + [guid]::NewGuid().ToString('N'))
cmake -S engine -B $auditBuild -G 'MinGW Makefiles' `
  -DCMAKE_C_COMPILER="$toolRoot\ucrt64\bin\gcc.exe" `
  -DCMAKE_MAKE_PROGRAM="$toolRoot\ucrt64\bin\mingw32-make.exe"
cmake --build $auditBuild --target cpu_checked_dll_client --parallel 2
```

## Limite

Este resultado fecha apenas a falha de entrada/link observada no cliente. Não
aprova o provider TCG, os fontes QEMU distribuíveis nem qualquer plataforma de
hardware.
