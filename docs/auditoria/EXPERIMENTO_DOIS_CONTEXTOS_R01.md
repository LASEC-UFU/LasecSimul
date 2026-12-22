# R01: duas instâncias ARM no mesmo serviço inicializado

O experimento privado criou duas instâncias reais `LqTcgArmInstance`/ARMv7M em um único bootstrap nativo. Cada uma recebeu seu core, NVIC/SysTick, mapa, ROM, RAM, runner e callbacks de host. Ambas executaram instruções Thumb pelo TCG, alternadamente na mesma thread proprietária. Isso demonstra isolamento nessa fronteira delimitada; **não entrega sessões reutilizáveis nem encerra R01**.

## Mudança ensaiada

O [runner](../../engine/integration/qemu-static/test_context_service.py) copia o pacote R02 para um diretório privado, altera somente as versões copiadas de `arm_core.c` e `arm_runtime.c` e compõe [arm-context-probe.inc](../../engine/integration/qemu-static/arm-context-probe.inc). A política admite a segunda CPU apenas durante o bootstrap explícito deste serviço, com uma CPU anterior conhecida e clock homogêneo de 16 MHz. A máquina de teste permite duas CPUs. Nenhum claim singleton é zerado. O provedor normal conserva sua recusa fora desse modo privado.

O hook RR continua sendo usado para inicializar e estacionar os dois owners; as fatias explícitas selecionam o `current_cpu` correspondente e exigem a thread proprietária. As memórias usam os mesmos endereços convidados em ambos os cores, com backing e código diferentes. Não houve criação de uma segunda máquina QEMU global, outro processo para representar a segunda CPU ou emulação sintética das instruções.

Cada worker é um processo de teste novo. Dentro do worker há duas CPUs nativas no **mesmo** processo e serviço. O fim do worker usa `_exit`: não descarrega a DLL nem alega liberar um serviço que ainda está retido. Esse limite é parte do teste, não um close aprovado.

## Resultado observado

| Prova | Resultado |
|---|---|
| Execução alternada, incluindo inversão da ordem no segundo par | 8 instruções iniciais, quatro por core |
| Registradores verificados após cada fatia, inclusive o core que não executou | `r0=8` e `r0=18`, sem alteração cruzada |
| Mesmo endereço RAM `0x20000000`, backing independente | valores finais 8 e 18 |
| Mesmo endereço MMIO `0x40000000`, callbacks independentes | uma escrita por core, valor/ciclo/size/endereço conferidos |
| Contadores próprios | 4 e 4 ciclos de orçamento; não são ciclos físicos exatos |
| Seleção/leitura por thread estrangeira | `-EPERM`, canários de saída preservados |
| Tentativa de close do core 0 | `-ENOTSUP`, instância permanece `CLOSING` |
| Core 1 depois da recusa de close do core 0 | outra instrução real executada, `r0=19`, contador próprio 5 |

Portanto foram verificadas nove instruções reais no caso positivo, além das chamadas que retornaram serviço sem executar instruções. O primeiro ensaio falhou porque o fixture exigia uma instrução já na primeira chamada. O diagnóstico mostrou `EXCP_INTERRUPT`, zero instruções e zero ciclos, após os kicks de inicialização/mapa. A versão corrigida aceita apenas essa saída explícita de serviço, com até oito tentativas por instrução, sem cobrar ciclos nem ignorar progresso parcial. O log preserva essas saídas; não se limpou `exit_request` para forçar o teste a passar.

Os controles negativos são executados na mesma DLL privada em processos novos:

1. Omitir a troca da CPU ativa: operação de mapa recusada (`-EINVAL`), processo 32.
2. Compartilhar o backing RAM indevidamente: comparação de memória detecta contaminação, processo 35.
3. Conservar o bloqueio singleton para a segunda CPU: realize recusado (`-EBUSY`), processo 31.

O caso positivo precisa terminar em processo 0 e publicar também as provas de thread estrangeira e peer após close. Ausência de crash, boot isolado ou log parcial não são aceite suficiente.

## Evidência e reprodução

O [manifesto](execucao/r01-two-contexts/manifesto.json) vincula o [ZIP de evidências](execucao/r01-two-contexts/evidence.zip), as fontes próprias exatas, a reconstrução final de 916 unidades e os casos. As iterações diagnósticas reaproveitaram objetos nativos com hashes conferidos e foram explicitamente marcadas como diagnósticas; a evidência final recompilou o pacote inteiro em outro diretório.

```powershell
python engine/integration/qemu-static/test_context_service.py `
  --packet "$MovedSourcePacket" --output "$FreshExperiment" `
  --descriptor "$DescriptorF405v3" --jobs 16
```

O pacote de fontes e o SDK necessários são os descritos em [R02](RECONSTRUCAO_NATIVA_R02.md). Nenhuma DLL, objeto ou fonte de terceiro foi publicada no ZIP textual. A DLL aceita e os cinco artefatos protegidos permaneceram inalterados. O ensaio usa o perfil M4/F405 existente, não certifica F411 ou outra ISA.

## Decisão para a próxima implementação

A hipótese de que toda a infraestrutura de mapas/runner precisaria ser duplicada ou reescrita ficou mais fraca: ela já distinguiu as duas CPUs no ensaio. A restrição de encerramento, por outro lado, foi observada em execução. `arm_address_space.inc` ainda requer `first_cpu == cpu` e nenhuma próxima CPU; `arm_retire_tcg.inc` e fases posteriores de `arm_core.c` também pressupõem singleton. Não basta retirar a recusa de `realize` da produção.

Próxima prova: autoridade de serviço sobre o conjunto de CPUs, encerramento por contexto sem invalidar o peer, grace periods/receipts e devolução dos buffers. Comparar esse custo com manter o serviço e reutilizar cores, e com isolamento por processo, antes de escolher o lifecycle de produção. Não promover esta admissão privada como API suportada.

Continuam pendentes: duas sessões sequenciais reutilizáveis, close completo individual e do grupo, falha parcial de cada contexto, clocks/frequências independentes, timers/IRQ/WFI combinados, causalidade entre MCUs, integração ao Core, soak/RSS, 1.000 sessões e benchmarks. Não se mediu ganho de velocidade, nem se resolveu a regressão histórica de IRQ a 100 kHz com este firmware mínimo.

Atualização posterior: o [experimento de encerramento do grupo](ENCERRAMENTO_GRUPO_R01.md) avançou a retirada de mapas/AS com peer vivo e a liberação terminal do grupo. O texto acima conserva o escopo da rodada inicial. Atenção à sua linha de log `status=-95`: o fixture imprimia esse número como literal, embora verificasse o retorno simbolicamente contra `ENOTSUP`. Não é uma medição daquele número; a instrumentação posterior registra o retorno real (-129 nesta toolchain) e preserva o log antigo.
