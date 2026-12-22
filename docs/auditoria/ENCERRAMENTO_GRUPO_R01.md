# R01: fechamento por owner e encerramento terminal do grupo

O experimento privado avançou do close recusado para fechamento de mapas/address space de um contexto enquanto o peer ainda executa, seguido da liberação dos dois objetos após o encerramento permanente do owner compartilhado. Isso não implementa reutilização do serviço nem destruição completa de uma CPU enquanto o owner continua vivo.

## Protocolo exercitado

1. Criar duas instâncias ARMv7M reais em um bootstrap e executar as provas anteriores de registradores, RAM, MMIO, orçamento e thread estrangeira.
2. Fechar o gate e os mapas do contexto 0; quiescer seus dispositivos e retirar o address space/listener sob autoridade explícita do grupo. A autoridade verifica owner, BQL, identidade das duas CPUs e ausência de CPU executando. Não reabre claims globais.
3. Aguardar as confirmações de retirada de mapas e address space sem esperar sob BQL. Marcar ROM/RAM do contexto 0 como `PAGE_NOACCESS`.
4. Executar outra instrução real no contexto 1, conferindo `r0=19`, orçamento de uma instrução e contador próprio 5. Os buffers antigos continuam inacessíveis.
5. Fechar mapas/address space do contexto 1, aguardar suas confirmações e proteger seus buffers. Encerrar o RR owner pela negociação nativa de parada/I/O cleanup.
6. Após o retorno permanente do owner, retirar os CPUs/TCG, aguardar RCU, liberar CPU/core/instância e conferir ambos os handles nulos. Repetir dispose dos handles nulos com sucesso.
7. Encerrar o serviço terminal: confirmar ausência de CPUs/graphs, drenar/join do worker RCU, liberar cache executável/contextos TCG e juntar a thread I/O. Liberar com `VirtualFree` os quatro buffers e restaurar a thread do host quando convertida em fibra pelo fixture.

Os objetos CPU/core do contexto 0 ficam retidos entre os passos 2 e 6: o RR ainda pode manter referências de pilha/metadados enquanto estacionado. Não se tomou a retirada do address space como autorização para liberar esses objetos antes da saída do owner.

## Metadados compartilhados: falha encontrada e corrigida no experimento

`rr_start_vcpu_thread` faz os cores compartilharem `CPUState.thread` e `halt_cond`. O finalizador nativo de cada CPU destrói/libera esses campos. A primeira tentativa de encerramento falhou em `qemu_cond_destroy`, com a condição já destruída; a evidência ficou como diagnóstico reprovado.

A primeira identificação de aliases examinava apenas a lista nativa de CPUs. Isso não basta: `cpu_exec_unrealizefn` remove a CPU dessa lista antes de a confirmação RCU permitir liberar seu objeto. A versão corrigida considera as instâncias em `OWNER_CLOSED`/`CPU_RETIRED`, cujos objetos CPU ainda estão vivos, e nunca desreferencia identidades de CPUs já liberadas. Só depois da saída permanente do owner, a primeira CPU a finalizar recebe metadados privados inicializados; o peer conserva a alocação compartilhada original. Cada alocação termina com um único dono. O ensaio exige exatamente uma separação para o grupo de duas CPUs.

Essa política foi ensaiada na forma privada fixa de dois cores, sem outros produtores. Não é autorização genérica para mover metadados de uma CPU em execução ou aplicar a mesma política a MTTCG/Xtensa multicore.

## Gates e evidências

O [runner](../../engine/integration/qemu-static/test_context_retirement.py) oferece diagnóstico com cinco unidades recompiladas e `--full` com todas as 916 unidades recompiladas. Só a reconstrução completa serve como evidência final. O [manifesto](execucao/r01-group-retirement/manifesto.json) vincula o [ZIP textual](execucao/r01-group-retirement/evidence.zip), receitas, fontes próprias exatas, comandos, logs e o diagnóstico reprovado.

| Caso | Aceite |
|---|---|
| Normal | mapas/AS fechados, peer executa, ambos os objetos liberados e serviço terminal encerrado |
| Pin externo de uma MemoryRegion do contexto 0 | confirmação de mapa permanece bloqueada; liberar o pin permite continuar e terminar |
| Omitir seleção de CPU | operação recusada antes de execução incorreta |
| Compartilhar backing RAM indevidamente | comparação detecta contaminação |
| Manter exclusividade no segundo realize | segunda CPU recusada |
| Retirar autoridade de grupo para AS | operação recusada simbolicamente com `ENOTSUP` |
| Negar separação de metadados compartilhados | detector recusa antes de chamar o finalizador com aliases inseguros |

São **27 workers** na execução final: 22 casos positivos de fechamento terminal, dos quais 11 incluem pin externo, e cinco controles negativos. Cada caso positivo tem duas CPUs no mesmo serviço. As repetições usam processos novos para variar o progresso dos callbacks; não são 22 sessões reutilizando o mesmo serviço e não substituem o gate de 1.000 ciclos/soak/RSS.

A DLL privada também passou nas 12 observações de ciclo de vida da API checked normal, usando clientes GCC e MSVC. A compilação do provedor nativo desta rodada é GCC/MinGW. Não se alegam duas toolchains compilando o provedor nativo. Fora do modo privado, a API normal continua exclusiva e terminal. A biblioteca de referência aceita e os cinco artefatos protegidos mantiveram seus hashes.

Reprodução com os insumos locais da etapa anterior:

```powershell
python engine/integration/qemu-static/test_context_retirement.py `
  --baseline "$PreviousTwoContextExperiment" --output "$FreshExperiment" `
  --descriptor "$DescriptorF405v3" --full --jobs 16 --repeat 10
```

O baseline contém `packet/` e `build/report.json` do [experimento anterior](EXPERIMENTO_DOIS_CONTEXTOS_R01.md), reconstruível com o pacote R02 e aquele runner. Os cinco objetos alterados são core, instância, runtime e os wrappers nativos de physmem/TB. Os arquivos de produção não foram substituídos por essas sobreposições. O ZIP público não contém DLLs, objetos ou fontes nativas de terceiros.

## Correção do registro de erro anterior

O fixture anterior comparava corretamente o retorno com `-ENOTSUP`, mas sua linha `CONTEXT_CLOSE status=-95` imprimia um número literal. Ela não prova que o número observado era -95. A instrumentação atual imprime o retorno efetivo e a comparação simbólica; nesta toolchain, o caso sem autoridade retornou **-129 (`ENOTSUP`)**. Os logs antigos não foram reescritos. Seu resultado defensável é a recusa simbólica, não aquele número literal. Antes da promoção da API, a convenção pública de erros também precisa ser consolidada para evitar que consumidores suponham números POSIX de outra plataforma.

## O que continua aberto

R01 permanece parcial: serviço reutilizável, sessões sequenciais no mesmo serviço, destruição individual completa com peer/owner vivos, falhas parciais por contexto, pedidos concorrentes durante close, clocks/timers/IRQ/WFI combinados e integração causal no Core. O worker ainda termina por `_exit` depois de o protocolo nativo finalizar; não testa `FreeLibrary` nem descarregamento dos demais globals QEMU/GLib.

O experimento usa o perfil M4/F405 de 16 MHz, não certifica F411, Xtensa, AVR ou SAM. Não mediu throughput, precisão de ciclos físicos, velocidades globais ou a regressão de IRQ a 100 kHz. O próximo passo é implementar a fronteira serviço/sessão reutilizável, usando este protocolo terminal como referência de propriedade e comparando seu custo com as alternativas previstas na auditoria.
