# Mil reaberturas de binding com peer persistente

Continuação: [cache ARM de 64 MiB](ORCAMENTO_CACHE_ARM_R10.md) confirmou a redução de compromisso privado em comparações diretas e incorporou o orçamento nos fontes após corpus/pressão/IRQ. Os dados abaixo conservam o provider anterior de cache padrão; não houve substituição da DLL instalada.

Avanço parcial de R01/R10: passaram **6.000 reaberturas**, distribuídas por seis processos, cada um com mil reaberturas de um slot enquanto uma segunda CPU emulada permaneceu ativa. São 6.006 sessões lógicas contando os peers. O ensaio valida essa modalidade de reuso; não demonstra mil reinicializações do runtime nativo, unload ou ciclo completo da aplicação.

## Implementação e composição

`CheckedCpuServiceTest.cpp` mantém as 64 rodadas e as duas linhas de saída anteriores quando chamado sem quantidade explícita. Agora aceita uma quantidade entre 64 e 4.096 no quinto argumento. A campanha usa 1.000. A opção de teste `broken` troca o incremento de uma instrução do programa próprio para verificar a rejeição pelo oráculo.

O cliente usa as classes reais `CheckedCpuService` e `CheckedCpuSession`, ligadas diretamente ao teste. GCC e MSVC recompilaram essas duas unidades e o cliente, com dependências de headers registradas. A mesma DLL ARM canônica `6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb` foi mantida, sem rebuild nativo. O descritor é F411 e os dois slots usam Cortex-M4F; não é certificação de placa/periféricos F411.

Cada processo cria um único serviço com dois objetos CPU persistentes. O peer é aberto uma vez; o slot 0 recebe mil bindings consecutivos. Cada binding tem novos buffers/callbacks, alternando 97 imediatos no programa de quatro instruções. O peer incrementa um registrador em cada rodada e conserva a sentinela observada em sua RAM e seu callback. O teste não roda o Scheduler, circuito, GUI, áudio ou FPGA.

As verificações exigem:

- Geração de binding de 1 a 1.000, contador zerado na abertura, quatro instruções/ciclos concluídos, avanço racional exato e consultas de tempo sem efeitos.
- MMIO e registradores esperados; callback da sessão corrente chamado uma vez; registrador, primeiro byte de RAM e contagem de callback do peer preservados em todas as rodadas. O fixture não compara toda a RAM de cada binding.
- Referências nativas ao buffer Flash liberadas após close; wrapper antigo recusa pedido de saída e leitura sem alterar o canário; close do serviço ocupado é recusado.
- Operações no owner errado recusadas; chamadas posteriores a close preservam o contrato.
- Encerramento terminal completo e `start()` posterior recusado com `EBUSY`, conforme a capacidade existente. Não foi introduzido restart nativo.

## Campanha executada

| Compilador | Modo | Reaberturas | Sessões com peer | Resultado |
|---|---|---:|---:|---|
| GCC | normal | 1.000 | 1.001 | passou |
| GCC | fronteira nativa | 1.000 | 1.001 | passou |
| GCC | exceção de callback na primeira sessão | 1.000 | 1.001 | passou |
| MSVC | normal | 1.000 | 1.001 | passou |
| MSVC | fronteira nativa | 1.000 | 1.001 | passou |
| MSVC | exceção de callback na primeira sessão | 1.000 | 1.001 | passou |

Na fronteira, o harness executa instruções reais do peer antes de retomar o core adiantado; não inventa ciclos nem fica consultando run com orçamento zero. No modo de exceção, a falha do primeiro callback é capturada na fronteira C++ e as 999 sessões seguintes continuam validadas.

As duas execuções sem quantidade explícita passaram com a saída compatível anterior: 65 sessões por execução, sem linhas de recursos. Somam 130 sessões adicionais. Os dois programas de incremento incorreto foram recusados, assim como seis controles de quantidade inválida. Nenhum log funcional apresentou aviso de cleanup em quarentena. Isso não cobre todos os caminhos possíveis de falha.

Os seis casos longos levaram juntos cerca de 701,5 segundos reais, sequencialmente. É duração da campanha de lifecycle, não taxa de execução de firmware ou ganho de throughput. O timeout de cada operação de close continuou limitado; não houve redução do protocolo de aposentadoria para acelerar o ensaio. A compilação usou um job e terminou antes dos testes.

## Recursos dos processos

O cliente amostra seu próprio working set, memória privada comprometida, CPU e handles a cada 64 rodadas e na rodada final, com flush do stdout. São 16 amostras por caso. Os agregados comparam rodada 64 com 1.000, não a criação com a destruição do processo.

| Compilador / modo | Privados inicial → final | Variação privada | Pico residente amostrado | Handles inicial/final/pico |
|---|---:|---:|---:|---:|
| GCC / normal | 1.047,906 → 1.049,387 MiB | +1,480 MiB | 19,199 MiB | 153 / 153 / 153 |
| GCC / fronteira | 1.049,637 → 1.049,543 MiB | −0,094 MiB | 19,277 MiB | 153 / 153 / 153 |
| GCC / exceção | 1.047,887 → 1.049,496 MiB | +1,609 MiB | 19,309 MiB | 153 / 153 / 153 |
| MSVC / normal | 1.049,477 → 1.049,391 MiB | −0,086 MiB | 19,125 MiB | 150 / 150 / 150 |
| MSVC / fronteira | 1.049,410 → 1.049,324 MiB | −0,086 MiB | 19,090 MiB | 150 / 150 / 150 |
| MSVC / exceção | 1.049,602 → 1.049,520 MiB | −0,082 MiB | 19,102 MiB | 150 / 150 / 150 |

Os handles ficaram constantes nos pontos amostrados; picos entre amostras podem não aparecer. A variação de memória não prova vazamento nem sua ausência. Estes são recursos do processo de teste que hospeda o Core de baixo nível e a DLL, não do executável principal ou do computador inteiro. Memória privada comprometida e residência são grandezas diferentes; cerca de 1 GiB comprometido não equivale a 1 GiB residente.

O [recibo adicional do cache TCG](execucao/r10-service-1000/cache-tcg.json) vincula o provider, a fonte de configuração e um preprocessamento com o compilador/configuração do grafo aceito. Ele confirmou registradores TCG de 64 bits, ponteiros de oito bytes e a definição-base `DEFAULT_CODE_GEN_BUFFER_SIZE_1` de 1 GiB. Os bootstraps ARM legado e serviço não fixam `tb-size`. Isso orienta testar um orçamento menor e medir seu efeito no compromisso de memória, desempenho e corpus; não identifica sozinho todas as alocações nem comprova a causa dos travamentos do PC. Nenhum orçamento foi alterado nesta etapa.

## Reprodução, evidência e limites

```powershell
python -B engine/integration/qemu-static/test_service_rebinding_1000.py --native <relatorio-nativo> --descriptor <F411.lqchip> --output <diretorio-novo>
```

O runner preserva a DLL e seus objetos/fontes, compila clientes privados e executa os casos sequencialmente. Os inputs nativos e SDKs inventariados continuam necessários; não é build limpo ou distribuição correspondente completa.

[Manifesto](execucao/r10-service-1000/manifesto.json) e [ZIP textual](execucao/r10-service-1000/evidencia-texto.zip): **27 entradas**, SHA-256 `e1ac1cf92904ad00c0547f738faa861c1cd2af5c418f3653452a6d6fb2849da4`, mais o recibo de cache separado. Logs publicados retiram somente as linhas de amostras brutas; hashes originais e dos textos filtrados estão registrados. Permanecem privados os dados brutos de recursos e logs de compilador. Sem binários, corpos de SDK/QEMU, sensores ou `logPC.csv`. O monitor privado anterior foi preservado.

Continuam abertos restart/unload/rollback nativos completos, outras arquiteturas e falhas, lifecycle do Scheduler/circuito/GUI, mil ciclos completos da aplicação e soak prolongado. IRQ100k em tempo real, causalidade de 1,714x, fidelidade física e plataformas, fontes/SDK/licenças/distribuição/CI também permanecem abertos. A meta integral segue ativa.
