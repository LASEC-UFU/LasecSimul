# Composição do checkpoint sem comandos privados — R02/R10

As composições diagnósticas anteriores conservam, intencionalmente,
ganchos de teste para reserva de relógio, checkpoint e observação de
empate de SysTick. Eles usam comandos por variáveis de ambiente e não
devem integrar uma composição candidata à distribuição. Os respectivos
aceites continuam válidos como provas experimentais; não são uma DLL
final promovida para o produto.

`test_checkpoint_prefix_api.py --without-test-hooks` acrescenta um perfil
separado. Nele, a consulta de frequência chama diretamente sua operação
normal, a captura de relógio volta a ter uma única entrada pública e os
helpers privados de inspeção/rearme do ptimer são retirados. Os três
includes diagnósticos e suas declarações também saem da composição.
As capacidades opcionais de checkpoint v1/v2, incluindo a barreira dos
helpers de exceção, permanecem disponíveis pela API usada pelo Core.

## Prova da composição resultante

A campanha `campaign-v1` passou em 192 processos GCC/MSVC:

- 30 casos de API v1, ausência e metadados incompatíveis;
- 120 diferenciais de prefixo, nas três frequências e dez programas;
- 26 guardas de v2, exceção/stack/vetor e DLL histórica;
- oito controles negativos das proteções de prefixo e helpers;
- oito execuções com variáveis de diagnóstico definidas, sem alteração
  de RAM, registradores, relógio ou MMIO em relação à referência.

Os 24 casos que usam os próprios comandos privados ficam exclusivamente
na campanha diagnóstica anterior de 208 processos. Não são contados como
execuções desse perfil sem ganchos. A diferença de contagem é explícita;
o restante do corpus público continua sendo executado.

A DLL não contém os nomes `LQEMU_TEST_ARM_CHECKPOINT`,
`LQEMU_TEST_ACTIVE_SYSTICK`, `LQEMU_TEST_CLOCK_RESERVATION` ou
`LQEMU_TEST_SYSTICK_MAXIMUM`. Os três primeiros eram comandos; o último
era um valor publicado pelo observador diagnóstico. A inspeção de símbolos
também exige ausência das funções privadas e do alias de captura
instrumentada. Permanecem os 205 exports/ordinais e os imports anteriores.

A publicação compara as 18 observações da API v1 e as 120 observações de
prefixo com o relatório congelado dentro do pacote diagnóstico aceito,
conferindo SHA-256 do arquivo e da entrada. As 138 observações têm os
mesmos estados e hashes da RAM. Assim, retirar a instrumentação não usa
um novo resultado esperado para esconder uma mudança de comportamento.

Foram recompiladas seis unidades nativas e reutilizados 716 objetos
verificados. A sexta unidade é o ptimer sem as duas funções de teste;
variantes recompilam somente a unidade afetada. Não houve compilação
concorrente nessa campanha nem medição de throughput.

O main oficial e os históricos de 32 épocas/18 processos do editor do
aceite anterior foram reutilizados, com conferência de suas entradas e
artefatos: não houve mudança nos fontes C++/TypeScript desse caminho e
não se contabiliza uma nova execução desses testes. A validação do perfil
nativo novo é a campanha pública acima.

O [manifesto](execucao/r02-checkpoint-public/manifesto.json) registra 255
entradas textuais. SHA-256 do pacote:
`2a544bb6b988fd8d3332536e8e57e42c9f1897c3531b8f9dfc388603742be1c5`.
Publicam-se fontes próprias, metadados e logs funcionais; DLLs, corpos
externos do SDK/helper e telemetria do PC permanecem fora do Git.

## Reconstrução e gates restantes

O comando é explícito e preserva o perfil diagnóstico padrão do runner:

```text
python -B engine/integration/qemu-static/test_checkpoint_prefix_api.py --without-test-hooks --native SDK_NATIVE_REPORT --active ACTIVE_SYSTICK_REPORT --previous-api CHECKPOINT_V1_REPORT --vs VS_BUILDTOOLS --output NEW_OUTPUT
```

Essas referências ainda são SDKs e composições externas verificadas. Este
avanço retira um impedimento à integração na receita, mas não é replay
independente: falta transportar o perfil para a receita/pacote reconstruível,
eliminar as dependências dos diretórios das campanhas e executar o build
completo/checkout limpo/CI e notices/fontes correspondentes. A DLL resultante
continua experimental e não foi promovida para o provedor padrão.

Também permanecem reserva integral do domínio contínuo, aceitação atômica
de tempo no Scheduler, lotes no driver, ganho medido de IRQ100k e os demais
gates de plataformas/fidelidade, lifecycle, velocidades globais/FPGA/CLP/
áudio/gráficos e RSS/soak. A meta integral da auditoria continua ativa.
