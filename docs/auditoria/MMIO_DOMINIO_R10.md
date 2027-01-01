# MMIO do domínio sem saída intermediária — R10

Continuação: [frame básico da IRQ](FRAME_IRQ_R10.md) chegou a 1,941369x no
mesmo fixture fechado, após combinar cache de tradução e reuso de permissão.
Faltam negativos de MPU/dirty; a continuação não fecha os gates de 3x/produto.

Continuação: [entrada persistente e sincronização reutilizada](DONO_PERSISTENTE_R10.md)
mediram 1,748643x no domínio fechado. O resultado abaixo pertence à etapa de
MMIO; a continuação mantém 3x e a integração ao produto pendentes.

O domínio CPU/timer chegou a **1,692973x**, razão pareada **5,102399** sobre o
Core atual no fixture fechado. A mudança desta etapa é permitir que o acesso
MMIO termine no mesmo dono, atualizando a IRQ e restringindo a concessão antes
de continuar. **Não é 3x nem uma promoção para o runtime do produto.**

## Ganho medido e composição

Mesmos modelos reais de timer/RCC, firmware IRQ100k, frequência de 16 MHz,
100 ms virtuais de aquecimento e 100 ms medidos. Sem tracing, snapshots ou
verificações diagnósticas nas janelas medidas. Ordem alternada por grupo.

| Comparação | Janelas | Resultado |
|---|---:|---|
| Mesmo executável/provedor, saída MMIO forçada | 14, em sete pares com a próxima linha | Mediana 1,417091x |
| Mesmo executável/provedor, MMIO terminado no domínio | mesmas 14 | Mediana **1,684083x**, razão **1,190643** |
| Core atual / domínio unitário / domínio em blocos | 21 | 0,331799x / 0,640755x / **1,692973x** |

Na segunda campanha, blocos/Core têm razão pareada **5,102399** e
blocos/unidade no mesmo domínio **2,641775**. As 14 janelas da comparação direta
não são adicionais para cada linha da tabela: são 14 ao todo, **35 janelas
medidas** nesta etapa. A variação de médias entre campanhas não é ganho isolado.

Em 100 ms virtuais medidos, as chamadas `run` caíram de **20.000 para 10.000**.
Há uma chamada por IRQ em vez de duas; as **10.000 chamadas idle** permanecem.
Nos 200 ms incluindo aquecimento, as duas variantes mantêm 240.007 instruções,
20.006 acessos MMIO e 39.998 mudanças de nível de IRQ. O ganho não descarta
trabalho ou altera os instantes virtuais.

## Caminho implementado

O export privado **209**, `lq_test_owned_mmio_api`, fornece duas operações:
atualizar uma IRQ da CPU corrente e limitar as unidades restantes depois da
instrução I/O atual. As APIs públicas checked continuam inalteradas. O provedor
combinado conserva também o export privado 208 do recibo agregado, em vez de
substituir uma experiência pela outra.

Uma referência ao contexto corrente dura apenas a chamada `instance_run` e é
retirada na saída. As operações recusam fora desse contexto, sem BQL, sem CPU
em execução/I/O permitido, com mais de uma CPU, durante checkpoint ou quando
a memória está vinculada ao executor vivo anterior. A atualização usa o mesmo
porto GPIO realizado do NVIC, conferindo o relacionamento CPU/NVIC/container.
O setter público entre slices mantém sua recusa de CPU em execução.

Essas guardas verificam **a fase de execução**, não provam que qualquer modelo
ou plugin pertence a um domínio reservado. O caller desta prova é confiável,
possui isoladamente os modelos e é responsável pelos timestamps. Não tratar o
getter como autorização geral para reentrar na CPU ou acessar modelos públicos.

O callback do adapter real atualiza a IRQ antes de continuar o handler. Adiar
a desativação até depois do retorno da exceção poderia reativar a interrupção
por nível. Uma escrita que muda o timer pode criar prazo menor que o grant
original: o novo limite usa a borda estritamente anterior a esse prazo e
`lq_tcg_host_io_limit_remaining`, que reduz ou mantém a concessão, sem ampliá-la.

Transações do modelo que preservam o clock da CPU podem terminar ali. Uma
mudança de frequência da CPU é recusada nesse caminho antes de aplicá-la à
CPU; o perfil nominal não foi ampliado para PLL/clock dinâmico. O callback só
deixa de pedir a saída quando as operações necessárias terminaram corretamente.
Exceções do adapter continuam convertidas em falha do callback, não escapam
pela ABI C.

Esse acesso ocorre sob o BQL nativo em modelos privados, no mesmo dono e sem
mutex de componente compartilhado. **Não copiar o caminho para modelos públicos
segurando locks do Core:** a integração exige desenho de propriedade e ordem
de locks próprios, além da reserva temporal.

## Verificação que sustenta o resultado

Execução unitária e em blocos com WFI coincidem com a referência do Core:
RAM completa, 17 registradores, contador/clock, snapshot público integral da
CPU e todos os 20.006 acessos MMIO com valores/timestamps. As recusas das duas
operações fora de contexto e de lookup com versão desconhecida são conferidas
na inicialização do cliente.

Uma variante do firmware próprio troca WFI por NOP, mantendo um laço ocupado.
Compara-se o Core, o domínio unitário e concessões de **1.024 unidades**, em
duas janelas de 1 ms incluindo aquecimento. Estado integral e trace MMIO também
coincidem. Esse caso é necessário: no firmware com WFI, a CPU poderia dormir
antes do prazo mesmo sem retrair a concessão, deixando o defeito sem exercício.

Dois provedores de controle alteram somente uma operação:

- **Sem atualização da IRQ:** o nível não é retirado durante o handler; a
  contagem do firmware recusa a execução. Teardown TCG/RCU limpo.
- **Sem retração:** o laço ocupado ultrapassa o prazo criado pelo timer; a
  progressão é recusada pelo guard de budget. Teardown limpo. A tentativa
  inicial do verificador esperava apenas outros diagnósticos; o log de `budget`
  foi inspecionado e incluído como a recusa esperada, sem aprovar a execução.

Além dos dois controles, passaram:

- Dois processos do BusFault real, unitário/blocos, com RAM, registradores,
  contador/clock e snapshot integral iguais; preservação da síndrome de replay
  da [etapa anterior](DOMINIO_CPU_TIMER_R10.md) continua ativa.
- **48 processos** do corpus vivo v1 em 12/16/168 MHz: ALU, FPU, MMIO, sleep,
  SMC, descarte, revisão e exit.
- Três processos do recibo 208, conferindo cada observação em cache contra a
  consulta original, mais entradas tardias com recuperação de zero/uma unidade.
  Isso revalida o executor CPU anterior; **não é recuperação do novo domínio
  CPU/modelos**, que ainda não possui checkpoint conjunto.

Duas unidades nativas recompiladas por variante e 720 objetos reutilizados.
O cliente novo recompila uma unidade e usa o Main verificado anterior. Recursos,
imports e os 208 exports anteriores/ordinais são preservados; só o 209 é novo.
Nenhum fonte do Core do produto ou header pendente de memória compartilhada foi
alterado por esta etapa.

## O que continua faltando

O domínio ainda usa execução fechada em um cliente experimental. Não há prova
de reserva de todos os produtores/observadores no Scheduler do produto, nem
checkpoint/rollback conjunto de CPU, memória, periféricos, filas e publicações.
Entradas concorrentes e comandos/debug durante a execução precisam de admissão
e recuperação antes da mutação. Os snapshots internos completos dos modelos
continuam sem comparação; trace e CPU iguais não fecham esse gate.

SysTick nativo ativo, frequência dinâmica, DMA/USART, multicore e outras
plataformas não foram certificados neste caminho. Gráficos, áudio e pinos
externamente observados precisam conservar as publicações nos instantes
virtuais corretos. O benchmark não representa esses custos de integração.

A próxima investigação deve medir separadamente o custo de idle/IRQ/modelos e
da entrada nativa agora que resta **uma** chamada `run` por IRQ. Ainda há uma
chamada idle e mudanças de IRQ entre slices. Um executor mantido no dono pode
amortizar chamadas, mas só deve ser escolhido com perfil e equivalência; não
remover verificações ou criar outra via pública de reentrada para obter o fator.
Em paralelo arquitetural, a integração requer snapshots explícitos dos modelos
e a reserva/recuperação no Scheduler, não um `memcpy` de `ClockSignals`.

3x exige aproximadamente **1,8 vez** o throughput atual desta prova, antes dos
custos da integração geral. Frequências configuradas permanecem preservadas.
Modos globais 1/1,5/2/2,5/3/livre, MCU/FPGA/CLP, sete plataformas/fidelidade,
lifecycle/soak/RSS e SDK/fontes/notices/CI/distribuição continuam no objetivo.
A auditoria integral segue ativa.

## Evidência preservada

[Manifesto](execucao/r10-mmio-possuido-v1/manifesto.json) e
[pacote textual](execucao/r10-mmio-possuido-v1/evidencias.zip), **345 entradas**.
SHA-256: `6dbded139c951fbfed499468e49553de5235024d92da4fb336136c8a5df23163`.
O fonte externo `translate-all.c` está representado por patch/hashes, sem cópia
integral. Não há DLL/OBJ, SDK completo ou telemetria do computador no pacote.

Fonte `source-v3`, Native `native-v2`, cliente `client-v1`, controles
`controls-v2`, comparação direta `direct-v1`, campanha `campaign-v1`, BusFault
`fault-v1`, corpus `regression-v1`, API 208 `accepted-v1`. As tentativas de
preparação/compilação e do primeiro verificador foram preservadas.
Ferramentas em `engine/integration/qemu-static/`: `owned_mmio_*`,
`prepare_owned_mmio.py`, `build_owned_mmio.py`, `test_owned_mmio*.py` e
`publish_owned_mmio.py`.
