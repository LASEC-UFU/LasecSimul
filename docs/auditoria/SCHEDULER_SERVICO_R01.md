# R01/R04: coortes do serviço no Scheduler real do Core

Em 22/12/2026, `CheckedCpuScheduler` ganhou uma sobrecarga que usa o serviço compartilhado e sua [leitura temporal](TEMPO_SERVICO_R01.md). Reutiliza o driver, o Scheduler e a fila do Core existentes. O construtor legado continua disponível e não seleciona automaticamente a nova rota. O escopo aqui é o host/driver real com callbacks de placa; a seleção pelo circuito da aplicação ainda não foi integrada.

## Contrato implementado

`serviceEpoch` deve ser criado na worker do Scheduler, depois do start do serviço, com todos os slots sem binding. Guarda uma origem comum: o piso inteiro em picosegundos da fronteira global nativa é deslocado até o instante aceito do Core. A fase racional permanece na representação do relógio. Cada core começa no máximo de seu relógio próprio e da fronteira global; não se zera seu relógio físico quando o contador de uma nova sessão volta a zero.

Todos os drivers da coorte começam no mesmo instante do Core em que a época foi criada. Start posterior é recusado antes de abrir uma sessão. A geração do binding precisa ser exatamente a seguinte à registrada na época. Nova época com binding ativo é recusada. Reutilizar o serviço após fechar a coorte exige amostrar outra época; não reinicia o serviço nativo terminal nem abre registries globais.

A rota usa timers settled do Scheduler e grants de uma instrução. O Core aceita o instante de conclusão antes de executar a instrução; entradas ordinárias e commits pendentes no mesmo timestamp são drenados antes de novo grant. A ordem FIFO existente desempata trabalho no mesmo instante. MMIO continua timestampado pela borda de conclusão, e seus commits são publicados pelo Core. A contabilidade confere o relógio e a geração nativos depois de cada grant. Fronteira nativa explícita pode devolver o controle ao peer, com limite de falta de progresso; não são fabricados ciclos.

Esse grant conservador permite que uma saída de outro MCU chegue entre instruções. Tem custo de chamadas/amostragem maior que um lote sem entradas intermediárias. Não houve benchmark de throughput nesta entrega, nem afirmação de ganho de velocidade ou sustentação de 3x/Livre.

## Provas executadas

O [manifesto](execucao/r01-service-scheduler/manifesto.json) e o [ZIP textual](execucao/r01-service-scheduler/evidence.zip) conservam fontes próprias congeladas, comandos de compilação, hashes de objetos/executáveis, configuração CMake e logs. O provedor nativo foi **reutilizado**, com o mesmo SHA256 do marco temporal anterior; não houve nova reconstrução das 916 unidades nativas nesta rodada. Os hosts do Core foram compilados novamente com GCC/MinGW e MSVC.

| Matriz | Resultado |
|---|---|
| Dois MCUs: 2 compiladores × 2 perfis temporais × 6 fatores × 5 modos | 120 casos aprovados, cada um com 3 coortes de 2 sessões: 720 sessões lógicas |
| Driver/Scheduler legado: 2 compiladores × 2 clocks × 6 fatores × 9 modos | 216 casos aprovados |
| Época com clock legado ou sem extensão temporal no provedor anterior | 4 recusas esperadas aprovadas |
| Controles: origem descartada ou grant antecipado, em ambos os compiladores/perfis | 8 rejeições esperadas, sem contar timeout como detecção |

Os seis fatores são `1`, `1.5`, `2`, `2.5`, `3` e `0` (Livre). Os perfis são o descritor de construção M4/F405 a 16 MHz e a variante de construção a 12 MHz para exercitar fases fracionárias; não são aceite de reset/fidelidade de um novo chip físico. A comparação de traces exige igualdade por perfil/modo entre todos os fatores e compiladores. Não mede a razão sustentada entre tempo virtual e tempo de parede.

Nos casos normais, cada firmware soma e publica seu valor por MMIO, lê a saída do peer e publica o recibo por outra escrita real da CPU. Uma entrada externa gera outra entrada no mesmo timestamp da leitura e altera o valor que o peer deve observar. Um observador quiet anterior à escrita confere ausência de publicação antecipada. O teste verifica valores, timestamps e ordem completa de escritas/entradas/leituras/recibos.

Os outros modos cancelam o core 0 ou injetam exceção no sample/commit, enquanto o core 1 continua até seu breakpoint e publica o recibo. As exceções são identificadas pela mensagem esperada, sem aceitar outra falha como equivalente. O modo `idle-refused` confirma a recusa explícita de idle após WFI, sem avançar seus ciclos, e a continuidade do peer. Cada coorte fecha seus handles e confirma a liberação dos backings; após a terceira, o serviço fecha terminalmente. Também se conferem três recusas de época ocupada e três starts tardios por caso.

O primeiro teste de cancelamento supôs que os dois cores começariam a coorte seguinte com o mesmo relógio próprio. O ensaio mostrou o peer preservando seu avanço maior. O oráculo foi corrigido para calcular as bordas de cada core a partir da mesma origem global, conservando a assimetria. O código não foi alterado para apagar essa diferença. As tentativas falhas e seus snapshots/logs estão separadas no ZIP e não recebem aceite. A preparação inicial também exigiu leitura UTF-8 explícita das fontes no coletor de includes.

Os controles modificam somente uma cópia do driver: remover o deslocamento da origem viola timestamps; habilitar execução antecipada viola a ordem esperada. Seus processos terminam com falha do oráculo. Cleanup retido nesses processos negativos não constitui prova de teardown bem-sucedido; o aceite de fechamento vem dos casos positivos. Os cinco artefatos protegidos e os provedores anteriores conservam seus hashes.

## Reprodução e pendências

Com os toolchains e artefatos locais inventariados nos marcos anteriores, executar em saída nova:

```powershell
python engine/integration/qemu-static/test_service_scheduler.py --provider <provedor-temporal.dll> --old-service <provedor-sem-extensao-temporal.dll> --descriptor <stm32f405-v3.lqchip> --fractional-descriptor <perfil-12MHz.lqchip> --output <saida-nova>
```

Para controles, usar outra saída com `--smoke --control drop-origin` ou `--smoke --control future-grant`; `passed=false` e `controlDetected=true` são esperados. `collect_service_scheduler.py` valida a matriz completa, traces, controles, fontes e hashes antes de gerar o pacote. O ZIP contém apenas texto, sem DLLs/executáveis/objetos ou fontes brutas de terceiros. A receita continua dependendo do pacote/toolchains locais; não é distribuição pública reconstruível só com checkout limpo.

Continuam pendentes: seleção/múltiplas instâncias no circuito da aplicação, publicação e cancelamento de todos os produtores, WFI/idle nativo suportado, timers e IRQ combinados, mudanças de clock, DMA e reinício/reset durante operação. `ServiceEpoch` é uma fronteira de coorte fechada, não hot-plug ou entrada tardia de MCU. O serviço homogêneo de até dois M4 não aprova Xtensa, AVR, SAM3X ou F411. A regressão de IRQ a 100 kHz, fatores/Livre em gráficos/FPGA/CLP/áudio, falhas nativas parciais, soak e distribuição/licenças mantêm seus gates. R01, R04 e a auditoria integral permanecem abertos.
