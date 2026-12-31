# Resultado nativo retido — R10

## Mudança implementada

O protótipo privado executa o prefixo no TCG uma vez, conserva CPU/RAM/clock
futuros e aborta o checkpoint para devolver o estado aceito original. A aplicação
posterior instala o resultado conservado sem executar novamente as instruções.
Isso substitui a duplicação da sondagem seguida de replay, que regrediu na IRQ.
Não houve integração com o Scheduler nem promoção ao produto nesta etapa.

O recibo informa token, contadores inicial/final, clock racional, bloqueio antes
de MMIO e trabalho bruto. SEAL restaura a origem; APPLY verifica o instante mínimo,
geração, CPU/NVIC/MPU/controladores/clock, identidade dos mapas e todos os bytes
de origem, incluindo código somente leitura e aliases. Mudança recusa sem aplicar
o resultado. DISCARD libera a reserva. Close recusa enquanto houver resultado
pendente; acesso por outra thread recusa. Request-exit permanece pendente.

O argumento de tempo aceito ainda é fornecido pelo chamador. Não constitui prova
de que o Core alcançou esse instante. A validação de bytes tampouco é uma trava
contra escritores concorrentes: exclusão do dono permanece obrigatória.

## Evidência funcional

Campanha final: **45 processos funcionais e dois controles negativos**, em
12, 16 e 168 MHz. Foram comparados RAM completa, 17 registradores, contador,
clock racional e o snapshot público nativo inteiro, incluindo o caso FPU.

- ALU, FPU, prefixo pré-MMIO, descarte e request-exit coincidem com referência.
- Depois de SEAL, a origem permanece visível e o snapshot original coincide.
- APPLY não acrescenta trabalho bruto; MMIO é executado posteriormente uma vez.
- Mudanças de RAM, código, IRQ, reset e frequência recusam a aplicação e preservam
  o estado alterado. Também foram testados chamada antecipada, thread estrangeira,
  close pendente, token consumido e descarte.
- Os mutantes que removem a checagem de tempo ou de bytes são detectados pelas
  respectivas asserções de recusa, sem aceitar um crash arbitrário como controle.

A comparação do snapshot completo encontrou o syndrome temporário deixado pelo
restore de tradução de uma instrução MMIO ainda não retirada. A correção preserva
o valor da origem somente nesse prefixo já certificado por checkpoint_prefix_safe;
não amplia os casos admitidos de instruções com efeitos parciais. A campanha
anterior que não passou essa comparação foi preservada e não recebeu aceite.
A gravação final dos snapshots usa modo binário explícito no Windows; o publicador
verifica tamanho, magic, hashes e igualdade byte a byte dos arquivos reais.

## Custo e limites

Não foi medido throughput IRQ nesta etapa. **3x não foi atingido nem demonstrado.**
Esta primeira implementação copia todos os backings mapeados, inclusive aliases,
aloca buffers por resultado e faz flush global dos TBs ao aplicar. Esses custos
são deliberadamente conservadores para validar o contrato; não são a arquitetura
final de desempenho. O limite privado é 16 MiB somados entre mapas com backing.

Três unidades nativas foram recompiladas por variante; 719 objetos do pai
compacto foram reutilizados com closure/hashes verificados. Foram preservados
205 exports/ordinais, imports e recursos; há uma única entrada privada extra,
ordinal 206. Apenas o cliente novo foi recompilado; quatro foram reutilizados.
Main usa o mesmo grafo pendente de memória gerenciada, cujos dois headers foram
arquivados como inputs, sem incluí-los neste commit. Um compilador por vez;
coletor do PC preservado, sem publicação de telemetria.

## Próxima integração

1. Coordenar o resultado retido com uma janela fechada de entradas e observadores
   reais, limitada por eventos quiet/loud, timers nativos, comandos e amostras.
2. Liberar o estado original antes de voltar ao Core; aplicar somente no rendezvous
   já aceito, após inputs empatados, com validação de ingresso sob o dono.
3. Diante de entrada antecipada, descartar/materializar o prefixo correto antes da
   mutação. A origem visível não substitui o progresso anterior à nova entrada.
4. Reduzir cópias/alocações/flush com journal de deltas, pool e invalidação por
   backing, preservando helpers/aliases/código executável; medir o custo agregado.
5. Comparar estado, MMIO, FIFO e amostras em toda fronteira, testar cancelamento,
   depois medir IRQ100k exclusivo/serviço sem compilação ou profiling concorrente.

A meta permanece 1 segundo real = 3 segundos virtuais, com frequências preservadas,
modos 1/1,5/2/2,5/3/livre globais, FPGA/CLP/áudio/gráficos e timestamps corretos.
Sete plataformas, fidelidade, lifecycle/soak/RSS, SDK/fontes/notices/CI e distribuição
continuam abertos. Esta etapa não encerra a auditoria.

## Reprodução e pacote

[Manifesto](execucao/r10-retained-block-v2/manifesto.json) e
[evidências textuais](execucao/r10-retained-block-v2/evidencias.zip): 199 entradas,
SHA-256 `3c575d3cc838bc2e77127a87e3ea8fdbf80378eb2cab90e7c4ef722485245160`.
Incluem wrappers/helpers próprios exatos, closure do pai, comandos, snapshots em
hexadecimal, logs e fontes de teste. Não incluem binários/SDK/corpos externos;
dependem dos inputs identificados nos recibos, sem alegar distribuição autossuficiente.

```powershell
python -B engine/integration/qemu-static/prepare_retained_block.py --compact <compact-report> --output <workspace/source-v3>
python -B engine/integration/qemu-static/build_private_native.py --native <workspace/source-v3/parent-native.json> --plan <workspace/source-v3/plan.json> --output <workspace/native-v3>
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --retained --core <main-report> --reuse <clientes-anteriores/report.json> --output <workspace/clients-v4>
python -B engine/integration/qemu-static/test_retained_block.py --experiment <workspace> --descriptor <descriptor> --output <workspace/campaign-v4>
python -B engine/integration/qemu-static/publish_retained_block.py --experiment <workspace> --output <publicacao-nova>
```

Usar diretórios novos e Python sem -O. O runner/publicador esperam os nomes de
subdiretório acima. As tentativas anteriores continuam no workspace; somente
native-v3/clients-v4/campaign-v4 sustentam este aceite funcional.

A etapa acima corresponde ao commit 00c23e975. A integração posterior e as combinações medidas estão em [IRQ_RETENCAO_COMBINADA_R10.md](IRQ_RETENCAO_COMBINADA_R10.md); os fontes do ZIP preservam a reprodução desta primeira versão.
