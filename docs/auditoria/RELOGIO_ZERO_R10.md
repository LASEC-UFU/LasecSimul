# Avanco nulo do relogio e IRQ100k - R04/R10 parcial

`lq_clock_advance` valida o relogio e retorna imediatamente para zero ciclos.
Antes, consultas de borda sem avanco executavam multiplicacao/divisao sobre
uma copia. Fase, validacao, erros e limites continuam com o mesmo contrato.
Os testes acrescentam identidade em fases fracionarias, estados invalidos e
bordas proximas do timestamp reservado, incluindo preservacao da saida em erro.

O runner `benchmark_checked_irq.py` aceita agora `--core-manifest` para validar
um grafo Core atual, mantendo o modo anterior `--accepted`. Isso permite medir
a composicao atual sem reutilizar um executavel antigo como se fosse atual.

## Evidencia

- [Engine](execucao/r10-relogio-zero-engine/manifesto.json): builds novos GCC/MSVC,
  65/65 testes por compilador e matrizes anteriores de loader/CRT/GPIO, Scheduler,
  ARM e controles da API.
- [Core](execucao/r10-relogio-zero-core/manifesto.json): build novo isolado MSVC,
  60 epocas C, 264 Timer0, 60 GPIO, 32 IPC e 12 casos F411.
- [Smoke anterior](execucao/r10-relogio-zero-antes/manifesto.json) e
  [posterior](execucao/r10-relogio-zero-depois/manifesto.json): executaveis
  construidos dos respectivos grafos, contador negativo e profiling separados.
- [Sete pares intercalados](execucao/r10-relogio-zero-pares/manifesto.json):
  mesmo DLL ARM, descritor e **mesmo arquivo ELF anterior para os dois hosts**,
  HSI nominal 16 MHz, Livre, CPU logica 4, 100 ms virtuais de aquecimento e
  100 ms medidos a 100 kHz. Cada execucao verificou 10.000 atendimentos.

As medianas foram 0,2498789x antes e 0,2604680x depois (razao 1,04238).
E um ganho observado de aproximadamente 4,2%, ainda sujeito a ruido do host;
nao e promessa de ganho universal. A comparacao usa dois executaveis, com
objetos comuns de fontes equivalentes e a alteracao do relogio no posterior.
Os hashes dos executaveis e dos inputs comuns foram preservados.

Os ELF gerados separadamente nos smokes tinham hashes diferentes. A primeira
tentativa de pareamento recusou essa diferenca; a campanha aceita usa o ELF
anterior exato em ambas as variantes. Nao se contou a tentativa recusada.
Nao houve compilacao concorrente durante os pares; monitores do diagnostico
do computador permaneceram ativos. Frequencia efetiva e toda carga externa
nao foram controladas. Nao se compara causalmente com 1,11x/1,71x historicos.

## Limites e proximo trabalho

100 kHz continua abaixo de tempo real. O diagnostico anterior atribuia cerca
de 5% do tempo ao settle; suprimir estabilizacao eletrica nao resolveria o
gargalo e nao foi implementado. Permanecem os custos dos eventos, callbacks,
fronteiras por instrucao e execucao nativa. A proxima investigacao precisa
separar esses custos sem remover fronteiras observaveis ou adiantar MMIO.

A reproducao das compilacoes simultaneas terminou sem travamento do computador;
os registros termicos e do sistema ficaram privados no Desktop/pasta de
diagnostico, fora deste pacote. Isso nao determina a causa de congelamentos
anteriores nem certifica estabilidade prolongada.

R10 e a auditoria integral permanecem ativos: IRQ100k, velocidades globais,
precisao, soak, hardware prioritario, corpus/perifericos/ISA restantes,
comparacao independente e distribuicao reconstruivel ainda precisam de aceite.
