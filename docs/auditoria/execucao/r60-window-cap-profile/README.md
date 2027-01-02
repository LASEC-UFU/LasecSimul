# R60 — decomposicao da fronteira de janela

Esta e uma amostra de profiling diagnostico, nao um benchmark de velocidade.
Foi usado o mesmo fixture IRQ100k F411, com 100 ms de aquecimento e 500 ms
virtuais medidos, clock racional, idle horizon 1, empty pump 1, CPU 4 e profiling
habilitado. O ambiente e a campanha R59 foram reaproveitados; binario e DLL
permanecem externos ao commit, com hashes registrados em `inputs.json`.

O Core atual registrou 100.000 tentativas e lotes aceitos; todas as 100.000
reservas coincidiram com um evento enfileirado. 49.990 tambem coincidiram com
o alvo `runUntil`. Nenhuma reserva foi limitada por evento quiet, passo maximo,
pacing, consumidor ou prazo dos produtores. Foram executados 550.000 ciclos em
lote, media de 5,5 ciclos. O resultado completo esta em `report.json` e a linha
bruta em `diagnostic.stdout.log`.

A leitura segura e que esta carga para em fronteiras loud do Scheduler. Isso
nao identifica ainda qual componente agenda cada evento. O perfil ligado custa
throughput; seu fator observado nao deve ser usado como resultado de velocidade.
O proximo experimento precisa identificar o componente/evento que cria a
fronteira e testar preparacao privada com commit/replay causal no Core.

Reexecucao: use os argumentos em `build-command.txt` para reconstruir o harness
a partir do checkout; execute `benchmark.exe` com os caminhos externos e
parametros registrados em `inputs.json`.
