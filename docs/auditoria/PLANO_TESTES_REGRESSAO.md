# Linha de base, validação e regressão

## Execução desta auditoria

Windows, GCC/G++ MinGW UCRT64 16.2.0, Ninja, Release; comandos e caminhos reais em `evidencias/commands.json` e `followup.json`. Build criado fora do repositório; binários protegidos não recompilados. Configure passou; build agregado falhou em `cpu_checked_dll_client.exe` (`wmain`/entrada de link). Segundo build `-k 0` preservou a falha e terminou os demais alvos. CTest retornou **46/46**, 2,84 s. Não apresentar essa execução como build integral aprovado, teste MSVC ou execução do provedor nativo.

Reprodução básica, escolhendo build externo novo:

```powershell
cmake -S engine -B <diretorio-externo> -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=<gcc.exe> -DCMAKE_CXX_COMPILER=<g++.exe>
cmake --build <diretorio-externo> -j 8
ctest --test-dir <diretorio-externo> --output-on-failure
python docs/auditoria/coletar_evidencias.py --output <diretorio-de-evidencias-novo>
```

O caminho de erro faz parte da baseline. Não adicionar flags/fixes neste pacote para obter verde. A futura correção precisa ter gate separado em GCC/MinGW e MSVC, com lookup real da DLL. Há testes que exercitam parser/modelo sem executar guest; registrar o tipo de oráculo por teste.

## Evidência histórica mantida

`evidencias/campanhas-index.json` registra hash/escopo e, quando disponível, comparação do hash do ZIP local. ZIP intacto não comprova toda afirmação textual nem autoriza somar campanhas cumulativas. A campanha `2026-12-22-arm-qom-properties-campaign.json` retém 72 positivos de retirement, 24 da base e 18 detecções negativas; não foi reexecutada como guest nesta auditoria. `provedor-local.json` confere identidade dos inputs locais; código fora do checkout ainda precisa ser empacotado para reconstrução independente.

## Gates por requisito

| Gate | Provas obrigatórias antes de futura simplificação |
|---|---|
| ISA | instruções/flags/registradores, exceções e limites; diferencial independente por arquitetura; CPU sintética não substitui teste de ISA |
| memória/MMIO | limites/tails, alinhamento/subword, permissões, aliases/bit-band pertinentes, read-clear/W1C e efeitos; DMA/CPU escrevendo código seguido de execução/invalidação |
| IRQ/reset | prioridades, máscaras, pendências, wakeup, reset parcial/total, entrada concorrente e ausência de reentrância; registrar erro suportado por backend |
| tempo | fases racionais, rollover/overflow, clock variável, eventos simultâneos, cancelamento, WFI e entrada externa no horizonte; distinguir nominal de ciclos físicos |
| periféricos | tabela registrador × modo × erro × gate clock × reset; fio e estado final/IRQ; modos avançados somente onde contratados |
| firmware real | corpus versionado HAL/ESP-IDF/Arduino AVR/SAM por chip; boot e uso de periféricos, interrupções, falhas, debug e baixo consumo |
| sessão/concor­rência | 1000 ciclos start/pause/resume/reset/close; falha em cada fase; owner correto; outro thread pedindo saída; duas instâncias e duas sessões sem estado cruzado |
| observação/velocidade | fatores 1/1,3/2,2/1,5/2,3/1 e Livre, troca em execução, gráficos lentos/FPGA/CLP/áudio, mesmos dados/ordem/timestamps, backpressure e taxa efetiva |
| longo prazo/memória | soak inicialmente 8h H, filas limitadas, ausência de crescimento monotônico após aquecimento; RSS/commit/reserva separados; objeto fechado não implica RSS zero |
| desempenho | protocolo intercalado do documento de desempenho, sem tracing misturado; regressão funcional bloqueia independentemente da taxa |
| distribuição/licenças | checkout limpo sem scratchpad, rebuild independente, notices/fontes/scripts, capacidade incompatível recusada; confirmar que só módulos desejados entram no linker |
| hardware | comparar casos delimitados com placa real e instrumento adequado; registrar firmware, cristal, revisão, alimentação, tolerância e amostragem; hoje pendente |

Falha intencional deve ter assinatura exata, processo terminado e timeout tratado como falha de investigação, não como detecção bem-sucedida. Oráculo não deve reutilizar a mesma implementação que tenta verificar. Recuperar referência por commit + recipe + firmware, não sobrescrever resultados antigos com nova composição.

## O que falta medir

Throughput/RSS da última composição, benefício por componente removido, custo dos registros de ownership, cache JIT em host limitado, multicore Xtensa e estratégia AVR. Não existe benchmark desta auditoria que permita converter linhas removidas em ganho de velocidade ou afirmar equivalência física dos chips.
