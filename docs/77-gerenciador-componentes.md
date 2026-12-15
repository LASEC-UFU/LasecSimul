# Personalize sua biblioteca de componentes

O gerenciador permite escolher as áreas de trabalho que aparecem no LasecSimul,
controlar quais dispositivos ficam instalados e organizar componentes próprios.
As escolhas são salvas no perfil local da extensão e valem para seus projetos.

**Onde abrir:** engrenagem do LasecSimul ou **Ctrl+Shift+P → LasecSimul: Settings**.
Na tela **Componentes e instalação**, o botão **Ajuda do gerenciador** abre o
guia ilustrado dentro do VS Code, inclusive sem internet. **Outras configurações**
leva aos demais ajustes da extensão.

![Visão geral do gerenciador com as quatro áreas e a família ESP32 filtrada na lista.](../extension/media/help/component-manager/visao-geral.png)

*Figura 1 — Os cartões escolhem as áreas; a tabela ajusta cada componente.
As capturas usam um perfil de demonstração. Nomes e contagens podem variar
conforme a versão e os componentes adicionados.*

## Neste guia

- [Instalado e visível](#instalado-e-visível)
- [Escolher as abas](#1-escolher-as-abas)
- [Escolher os dispositivos](#2-escolher-os-dispositivos)
- [Habilitar os itens internos da Espressif](#3-habilitar-os-itens-internos-da-espressif)
- [Adicionar componentes próprios](#4-adicionar-componentes-próprios)
- [Organizar áreas e pastas](#5-organizar-áreas-e-pastas)
- [Aplicar e reinstalar](#6-aplicar-e-reinstalar)
- [Resolver situações comuns](#resolver-situações-comuns)

## Instalado e visível

| Situação | Arquivos | Componente na paleta |
| --- | --- | --- |
| **Instalado** e **Visível** marcados | Disponíveis para uso | Aparece na área e na pasta escolhidas, se a área estiver habilitada |
| **Instalado** marcado e **Visível** desmarcado | Permanecem instalados | Fica oculto; circuitos existentes continuam usando o dispositivo |
| **Instalado** desmarcado em um opcional | Arquivos exclusivos são removidos após aplicar, quando dispensáveis | Fica fora da paleta |
| **Sempre instalado** em um item do núcleo | Permanecem disponíveis no núcleo | A opção **Visível** controla sua presença na paleta |

**Para apenas simplificar a paleta, desmarque Visível.** Para retirar os arquivos
de um componente opcional, desmarque **Instalado** e aplique as alterações.

![Componente do núcleo com a indicação Sempre instalado e a opção de visibilidade.](../extension/media/help/component-manager/componentes-nucleo.png)

*Figura 2 — Os componentes do núcleo podem ser ocultados e continuam disponíveis
para os circuitos que já os utilizam.*

## 1. Escolher as abas

Os quatro cartões correspondem às abas **Analógico**, **Digital**, **Controle** e
**Miscelâneos** da paleta.

1. Mantenha marcadas as áreas com as quais deseja trabalhar.
2. Desmarque as demais. Isso oculta a aba e seleciona a desinstalação de seus
   componentes opcionais.
3. Revise os dispositivos na tabela. Use o filtro de área para examinar uma área
   por vez.
4. Clique em **Aplicar alterações**.

![Analógico e Digital habilitados, com Controle e Miscelâneos desmarcados.](../extension/media/help/component-manager/escolher-abas.png)

*Figura 3 — Exemplo de seleção de duas áreas. Ao habilitar uma área novamente,
seus componentes opcionais são selecionados para instalação; depois você pode
ajustar os dispositivos individualmente.*

Uma biblioteca voltada a circuitos eletrônicos pode usar Analógico e Digital.
Um trabalho de controle com telas e conectores pode usar Controle e Miscelâneos.
A seleção organiza a biblioteca disponível; o circuito aberto continua sendo
tratado como um projeto completo.

Uma área desmarcada pode conter um dispositivo usado por uma placa instalada
em outra área. O gerenciador mantém essa dependência instalada e informa o
motivo ao aplicar.

## 2. Escolher os dispositivos

Use a busca para encontrar um componente pelo nome, pela pasta ou pelo
identificador. O filtro ao lado limita a lista a uma das quatro áreas.

1. Localize o componente.
2. Marque ou desmarque **Instalado**, quando houver essa opção.
3. Ajuste **Visível** conforme desejar que ele apareça na paleta.
4. Clique em **Aplicar alterações** e leia a mensagem de resultado.

![SSD1306 selecionado para desinstalação, com o controle de visibilidade desativado.](../extension/media/help/component-manager/instalar-dispositivo.png)

*Figura 4 — O SSD1306 está selecionado para desinstalação. A opção de visibilidade
fica indisponível enquanto “Instalado” está desmarcado. A remoção acontece ao
aplicar, se o dispositivo não for necessário.*

Para ajustar vários itens, faça primeiro a busca ou selecione uma área e use:

| Ação | Efeito sobre os resultados da lista |
| --- | --- |
| **Mostrar resultados** | Marca a visibilidade dos componentes encontrados |
| **Ocultar resultados** | Desmarca a visibilidade dos componentes encontrados |
| **Instalar opcionais da lista** | Seleciona a instalação dos opcionais encontrados |
| **Desinstalar opcionais da lista** | Seleciona a desinstalação dos opcionais encontrados |

Essas ações respeitam o filtro atual. Os itens com **Sempre instalado** permanecem
instalados. Um componente selecionado para remoção também pode ser mantido por
uma dependência ou pelo circuito aberto.

## 3. Habilitar os itens internos da Espressif

Por padrão, a pasta Espressif apresenta as duas placas completas:

- **ESP32 DevKitC V4 (placa completa)**;
- **ESP32-S3 DevKitC-1 (placa completa)**.

**QemuDevice**, **ESP32-S3** e **ESP32-WROOM-32 (módulo)** começam ocultos.
Para disponibilizar um deles:

1. Digite **ESP32** na busca do gerenciador.
2. Confirme que o item está instalado.
3. Marque **Visível** na linha desejada.
4. Clique em **Aplicar alterações**.

![Lista ESP32 com a visibilidade de QemuDevice e ESP32-S3 habilitada.](../extension/media/help/component-manager/habilitar-espressif.png)

*Figura 5 — A busca por ESP32 também encontra o QemuDevice pelo identificador
de sua família.*

As placas completas dependem de componentes internos para funcionar. Ocultar
esses componentes simplifica a paleta e mantém seu uso dentro das placas.
Tentar desinstalar uma dependência de uma placa ainda instalada faz o gerenciador
preservá-la e explicar a decisão na mensagem de resultado.

## 4. Adicionar componentes próprios

Abra **Adicionar componente próprio**. São aceitos arquivos **.lsdevice** e
**.lssubcircuit**, acompanhados dos arquivos e componentes de que dependem.

1. Escolha a área de destino, como **Digital**.
2. No campo de pasta, selecione um caminho existente pelas sugestões ou digite
   um novo. Por exemplo: **Portas/Minha biblioteca**.
3. Clique em **Escolher arquivo e adicionar…**.
4. Selecione o manifesto do componente.
5. Confira a mensagem de resultado e procure o item no destino escolhido.

![Importação preparada para Digital e Portas/Minha biblioteca.](../extension/media/help/component-manager/adicionar-componente.png)

*Figura 6 — A barra “/” separa os níveis da pasta na paleta.*

O gerenciador copia o manifesto e suas dependências de arquivo para o
armazenamento do LasecSimul. Os arquivos originais são preservados. Se a área
de destino estiver desabilitada, ela é habilitada durante a importação.

Se houver outras alterações pendentes na tela, elas são aplicadas junto com
a importação. Pacotes com bibliotecas nativas podem exibir a confirmação de
confiança já usada pelo LasecSimul.

A importação verifica identificadores duplicados, dependências de arquivo e
dependências de componentes. A mensagem apresentada indica o que precisa ser
corrigido quando o pacote não pode ser carregado.

## 5. Organizar áreas e pastas

1. Localize a linha do componente.
2. Escolha o destino na coluna **Área**.
3. Na coluna **Pasta**, selecione uma sugestão ou digite o caminho desejado.
4. Clique em **Aplicar alterações**.

![SSD1306 reorganizado em Miscelâneos e Minha biblioteca/Displays.](../extension/media/help/component-manager/organizar-pastas.png)

*Figura 7 — O mesmo controle de organização pode ser usado nos componentes próprios.*

O caminho **Minha biblioteca/Displays** cria os grupos **Minha biblioteca →
Displays** na paleta. A pasta é uma organização visual da biblioteca; os arquivos
importados permanecem no armazenamento gerenciado da extensão.

Nomes vazios e segmentos como `.` ou `..` não são aceitos. Use `/` para separar
as pastas. Para localizar um componente movido, pesquise seu nome na paleta
ou no próprio gerenciador.

## 6. Aplicar e reinstalar

**Pare a simulação antes de aplicar alterações.** Uma simulação pausada também
precisa ser parada.

Enquanto você edita, a tela mostra **Alterações ainda não aplicadas**. Após
**Aplicar alterações**, as escolhas são gravadas e a paleta é atualizada.
Não é preciso recarregar a janela para uma alteração comum de visibilidade ou
de organização.

O gerenciador preserva os componentes utilizados pelo circuito aberto,
as dependências transitivas de dispositivos instalados e os arquivos
compartilhados que continuam necessários. A mensagem identifica os itens mantidos.

Para reinstalar um opcional, marque **Instalado**, ajuste **Visível** e clique
em **Aplicar alterações**. A reinstalação usa o cache compactado local e funciona
sem internet enquanto o pacote estiver disponível nesse cache.

No Windows, uma biblioteca nativa pode estar em uso. Quando isso acontecer,
o componente sai da paleta e a mensagem informa que alguns arquivos serão
removidos ao recarregar a janela. Use **Ctrl+Shift+P → Developer: Reload Window**
para concluir essa remoção.

A desinstalação retira os arquivos ativos exclusivos. O cache compactado de
reinstalação e os arquivos compartilhados necessários continuam ocupando espaço.
Cada arquivo compartilhado tem uma única cópia no cache.

## Resolver situações comuns

| Situação | Como proceder |
| --- | --- |
| O componente está instalado e não aparece | Verifique **Visível**, a área habilitada, a pasta escolhida e o filtro da paleta |
| A aba foi desmarcada, mas alguns componentes continuaram instalados | Leia a mensagem: podem ser dependências de outros dispositivos ou estar em uso no circuito aberto |
| Não existe uma caixa para desinstalar | **Sempre instalado** identifica itens do núcleo e arquivos protegidos no ambiente de desenvolvimento |
| A remoção ficou pendente | Recarregue a janela quando a mensagem indicar arquivos em uso |
| A tela pede para parar a simulação | Use **Parar**; pausar não libera a alteração da biblioteca |
| O componente foi movido e ficou difícil de achar | Pesquise o nome e confira **Área** e **Pasta** |
| A importação aponta uma dependência ausente | Inclua o arquivo indicado junto ao pacote ou disponibilize o componente necessário |
| A importação aponta um identificador duplicado | Use um identificador próprio ou reutilize a entrada existente |
| O pacote de reinstalação está ausente | Restaure o cache a partir de um backup. O gerenciador precisa desse pacote para reinstalar sem internet |

## Informações para manutenção

As escolhas ficam no armazenamento global do perfil, em
`component-manager/index.json`. Os pacotes ficam em `component-manager/cache`,
com arquivos compartilhados armazenados uma única vez. As bibliotecas filtradas
em `component-manager/libraries` informam ao núcleo quais pacotes estão instalados.

No modo de desenvolvimento, arquivos fora da instalação empacotada e do
armazenamento de componentes próprios são preservados. O gerenciador não remove
os arquivos do código-fonte.

O guia offline está em
[`extension/media/help/component-manager/index.html`](../extension/media/help/component-manager/index.html).
O Help Center publica a mesma página em `guides/component-manager/`.

Dentro de `extension/`, use:

- `npm run docs:capture-components` para atualizar as capturas;
- `npm run test:component-settings` para validar o gerenciador;
- `npm run docs:generate` para gerar a Central de Ajuda;
- `npm run docs:check` para verificar a documentação e seus links.
