# IRQ100k: retirar consultas duplicadas não bastou

O usuário autorizou remover camadas e trabalho excedente, inclusive com
retrabalho arquitetural, priorizando velocidade. Essa autorização orienta a
execução: medir a carga integrada, eliminar caminhos sem ganho comprovado e
concentrar a implementação na redução das fronteiras por instrução. Não muda
o contrato temporal: frequências configuradas preservadas, eventos e amostras
nos instantes virtuais corretos, 3 segundos virtuais por segundo real a 3x.

## Mudança executada

O novo recibo mínimo reúne o run normal e o contador absoluto concluído em
uma chamada ao runtime. O contador é lido no mesmo dono imediatamente após
o run e sua sincronização temporal. Elimina a segunda consulta `cycles()`
na contabilização exclusiva, sem coletar idle/deadlines/17 registradores em
cada instrução. Não mantém cache de estado que possa sobreviver a mutações.
O serviço/coorte continua no caminho anterior.

O caminho medido não instala previsor Thumb, não faz sondagem/checkpoint e
não muda o quantum ou a fila de eventos. Mantém o run/sync normal, igualdade
entre contador nativo e contador do driver, validação do recibo, falhas de
tempo e stepping unitário. A remoção é deliberadamente isolada para verificar
se uma travessia a menos por execução resolve uma parte material da carga.

## Resultado real e decisão

Sete pares alternados por backend, 28 janelas medidas sem trace/profiling,
100 ms virtuais de aquecimento e 100 ms medidos, 10.000 IRQs por janela,
CPU4 com afinidade restaurada, clock racional e fator livre. Nenhuma
compilação concorreu com as janelas.

| Backend | Mediana candidata | Razão pareada candidato/referência |
|---|---:|---:|
| Exclusivo | 0,295923x | 1,004672 |
| Serviço, controle sem recibo novo | 0,303683x | 0,993616 |

O ganho de aproximadamente 0,47% no exclusivo não demonstra melhora estável
ou suficiente. **Não promover esse candidato isolado como otimização de
produto.** Também não apresentá-lo como progresso de IRQ para 3x. O efeito
pequeno não prova que toda consulta seja gratuita; mostra que essa retirada,
nessa composição e carga, não mudou o resultado de forma material.

A prioridade passa a ser eliminar passagens completas do Scheduler por
instrução e reter blocos executados até a aceitação causal, conforme
[o contrato arquitetural](SONDAGEM_TCG_IRQ_R10.md). Não continuar expandindo
recibos/decoders ou reduzindo consultas isoladas como se isso entregasse a
ordem de grandeza necessária. Usar o recibo mínimo como peça do coordenador,
caso a integração final o necessite, sem atualizar SDK apenas por este teste.

## Verificação e composição

Oito janelas funcionais separadas compararam RAM completa, 17 registradores,
contador lógico e cinco campos do clock nos pontos warm/end; o trace MMIO
completo também coincidiu. No modo diagnóstico, cada recibo foi conferido
contra `cycles()` separado. Esse modo terminou antes das medições.

O controle negativo altera somente o contador retornado. O driver o detectou
com `checked CPU counter diverged`; o estado guest não foi alterado pela
mutação do recibo. A inspeção PE conferiu os 205 exports/ordinais originais,
imports e recursos. Uma entrada privada foi acrescentada no ordinal 206.
Não se trata de nova capacidade pública.

Uma unidade nativa, engine, foi recompilada por variante; 721 objetos do
v10 completo foram reutilizados por hashes/closure. O builder privado ganhou
suporte a exports adicionais explícitos: exige prefixo de teste, ordinais
novos contíguos e definição exatamente igual à antiga mais as entradas
declaradas. O modo sem exports extras conserva as verificações anteriores.

Baseline e candidato foram ligados ao mesmo Main reconstruído, com entrada,
componente, driver e Session privados. O Main inclui os dois headers pendentes
de memória gerenciada, arquivados como inputs; não é benchmark do HEAD anterior
sem eles. Apenas um compilador por vez; sem rebuild completo, promoção ou
alteração no provedor de produção. O coletor do PC permaneceu ativo e seus
dados continuam privados.

## Evidência e reprodução

[Manifesto](execucao/r10-irq-minimal-account-v1/manifesto.json) e
[ZIP textual](execucao/r10-irq-minimal-account-v1/evidencias.zip): 102 entradas,
SHA-256 `0eb56fb6a7d1ed6071b826c1b54082909f637e3e1edc966676eba4cc4c011c2b`.
O publicador verifica os estados, traces, hashes, superfície PE e recalcula
as medianas. Fontes próprios exatos e receitas estão incluídos; DLL/OBJ,
SDK, corpos externos e telemetria foram excluídos.

```powershell
python -B engine/integration/qemu-static/prepare_run_account.py --native <v10-report> --output <workspace/source-v1>
python -B engine/integration/qemu-static/build_private_native.py --native <v10-report> --plan <workspace/source-v1/plan.json> --output <workspace/native-v1>
python -B engine/integration/qemu-static/build_irq_run_account.py --core <main-report> --output <workspace/baseline-v1> --baseline
python -B engine/integration/qemu-static/build_irq_run_account.py --core <main-report> --output <workspace/candidate-v1>
python -B engine/integration/qemu-static/run_irq_account_campaign.py --experiment <workspace> --reference <fixture-report> --output <workspace/campaign-v1>
python -B engine/integration/qemu-static/publish_irq_run_account.py --experiment <workspace> --output <publicacao-nova>
```

Diretórios novos, Python sem `-O`. O runner espera os nomes mostrados;
o fixture/SDK/grafo externos continuam identificados por recibos e não são
substituídos pelo ZIP. IRQ100k 3x, velocidades globais/FPGA/CLP/áudio/gráficos,
sete plataformas/fidelidade, lifecycle/soak/RSS e SDK/fontes/notices/CI/
distribuição permanecem abertos. A auditoria integral continua ativa.
