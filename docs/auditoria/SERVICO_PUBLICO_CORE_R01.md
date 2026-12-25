# R01: serviço público experimental e host real do Core

Atualização de ciclos: [mil reaberturas por processo](MIL_REAPERTURAS_SERVICO_R10.md) amplia o cliente real para seis casos com 6.000 reaberturas e peer persistente, preservando o default de 64 rodadas. A DLL nativa permanece igual; há agregados de memória/handles e oito controles negativos. Esse reuso lógico não aprova restart/unload do runtime ou ciclo completo da aplicação.

Em 22/12/2026, a fronteira de [sessões reutilizáveis](SESSOES_REUTILIZAVEIS_R01.md) passou a ter uma capacidade C pública opcional e um host de baixo nível no Core. O bootstrap e a política de propriedade dessa capacidade pertencem ao produto; não dependem de inicialização fornecida pelo fixture privado. R01 e o objetivo integral da auditoria continuam abertos.

## Implementação e contrato

`engine/cpu/include/lqemu/cpu_service.h` publica `LqCpuServiceApi`, versão 1, com tamanho de 64 bytes em Windows x64. O serviço copia os perfis antes do start, admite um ou dois cores ARM M4 com clock inicial igual e fornece sua própria tabela checked de CPU. A seleção continua explícita: o caminho legado permanece exclusivo e não muda automaticamente para o serviço.

`arm_service.inc`, composto em `arm_runtime.c`, mantém uma máquina, owner/fibra e infraestrutura I/O/TCG/RCU compartilhados. Cada slot conserva CPU, memória e domínio nativo; cada sessão recebe binding/handle próprio. Fechar a sessão drena seu binding e permite reabrir o slot enquanto o peer permanece disponível. Fechar o serviço com handles reservados retorna busy sem consumir o handle. O encerramento final retira mapas/AS, encerra o owner, resolve a posse dos metadados RR compartilhados e libera o grupo.

`CheckedCpuService` carrega e valida a capacidade, copia os perfis e conserva o módulo. A nova sobrecarga de `CheckedCpuSession` usa esse serviço e sua tabela de CPU, sem consultar o adaptador legado de clock. Operações de controle pertencem ao owner; a exceção concorrente de `request_exit` continua sujeita à garantia de vida do handle.

As capacidades anunciam operações básicas, debug e IRQ. Timer, idle, clock e snapshot não são anunciados. Orçamento positivo sem avanço por fronteira nativa retorna `LQ_CPU_SERVICE_FRONTIER` via `RUN_SERVICE`: o chamador precisa escalonar o peer, sem polling de orçamento zero nem ciclos inventados. Este protocolo de baixo nível ainda não é integração ao Scheduler/circuito.

O serviço nativo continua único por processo. Suas sessões são reutilizáveis antes do shutdown terminal; criar outro serviço depois desse shutdown e descarregar a DLL não são capacidades aprovadas. Falha após realização nativa parcial ainda pode exigir retenção/quarentena e recusar cleanup; não há aprovação de recuperação completa desse caminho.

## Evidência executada

O [manifesto](execucao/r01-public-service/manifesto.json) e o [ZIP textual](execucao/r01-public-service/evidence.zip) conservam comandos, fontes próprias congeladas, hashes e logs.

| Gate | Resultado |
|---|---|
| Reconstrução nativa completa | 916 unidades, 2.460 dependências; sem reutilizar objetos nativos; unidades nativas alteradas sem warnings |
| Core real com GCC e MSVC | normal, fronteira e exceção de callback: 6 execuções, 65 sessões por execução, 390 sessões lógicas no total |
| ABI C pública com GCC e MSVC | tamanho 64; planos de 2 cores e variante de 1 core aprovados |
| Recusas da ABI | lookup/versão/plano/modelo/índice inválidos, owner errado e close busy preservam contrato e outputs |
| Propriedade dos perfis/handles | cópia antes do start, close sem start e sessão fechada antes de CPU start aprovados |
| Compatibilidade nativa legada | 12 observações aprovadas; caminho normal continua exclusivo/terminal |
| Core legado | 108 casos aprovados, incluindo fatores e clocks do caminho anterior |
| Build/CTest portátil Release | GCC 46/46 e MSVC 46/46 |
| Provedor histórico sem capacidade | novo host recusa explicitamente em ambos os compiladores |

Os casos do Core conferem MMIO, RAM, registradores e contadores independentes, reutilização de slot com peer, referências a buffers liberadas, handles antigos recusados, close busy recuperável e operações em owner incorreto. Na fronteira, o peer executa oito instruções de branch verificadas. Exceções de callback são capturadas no Core e não atravessam a ABI C.

Um diagnóstico anterior reutilizou objetos explicitamente e aprovou os seis casos do Core. A aceitação final recompilou toda a composição. A configuração diagnóstica inicial falhou por falta dos headers públicos vizinhos no diretório copiado; a preparação foi corrigida antes da reconstrução aceita. O verificador CTest precisou aceitar o texto e espaçamento da versão instalada; os testes retornaram sucesso e seus logs foram preservados. A variante single-core foi refeita com PATH UCRT correto após falha inicial de compilação. Esses ajustes do harness não são ganhos de desempenho.

O manifesto identifica o HEAD anterior à mudança e os hashes exatos do novo conjunto. Os bindings de fontes históricas que mudaram estão enumerados; não se afirma que todas as fontes antigas permaneceram idênticas. A DLL de referência, seus objetos e os cinco artefatos protegidos foram preservados. O novo provedor tem SHA256 `b73f5d937909c101d91e21d2bdae2b0f256381689b711c147a9d028d6b6e6b45`.

## Reprodução e limites

Com o pacote local e os toolchains descritos em [R02](RECONSTRUCAO_NATIVA_R02.md), executar em diretório de saída novo:

```powershell
python engine/integration/qemu-static/test_service_api.py --baseline <experimento-dois-contextos> --output <saida-nova> --descriptor <stm32f405-v3.lqchip> --full --jobs 16
```

O baseline contém `packet/` e `build/report.json` verificados pelo script. A receita usa fontes/dependências locais inventariadas; não constitui um SDK público reconstruível somente com checkout limpo. O ZIP publicado contém apenas texto, sem DLLs, executáveis ou fontes brutas de terceiros.

Próximos gates: integrar o horizonte ao Scheduler, ligar produtores/timers/IRQ/idle/clock com causalidade comum, exercitar falhas parciais e corpus, ampliar ciclos/soak/RSS e concluir a política de lifecycle. F411, Xtensa LX6/LX7, AVR e SAM3X continuam exigindo implementação/aceite próprios. Não houve benchmark novo de IRQ 100 kHz, certificação física nem aprovação de licenças/distribuição.

Permanece o requisito global de velocidades 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre para MCU, FPGA, CLP, gráficos e áudio. O fator altera a relação com tempo de parede preservando timestamps, ordem e dados no tempo virtual; cinco minutos simulados a 5,00x devem consumir um minuto real quando o PC sustentar a carga. A vazão desses fatores ainda precisa ser medida na composição integrada.

## Atualização: recuperação da preparação do host

A [correção posterior no host](RECUPERACAO_HOST_SERVICO_R01.md) permite
repetir a carga/validação/criação quando ainda não existe handle, mantendo
o owner e o módulo carregado. Também evita publicar capacidades opcionais
parciais após validação recusada. Passaram fixtures GCC/MSVC e 780 sessões
lógicas com a DLL ARM intacta. Essa recuperação da fronteira do Core não
aprova rollback de bootstrap nativo, restart ou unload do serviço.

O [fechamento de bootstrap M4 falho](FALHA_BOOTSTRAP_SERVICO_R01.md)
posteriormente conectou ao serviço de um core as formas de rollback já
validadas da instância. Passaram 50 fechamentos com falhas injetadas e a
regressão Core final de 792 sessões lógicas. O serviço continua terminal
após cleanup; falhas de dois cores/M3 e restart/unload permanecem abertos.
