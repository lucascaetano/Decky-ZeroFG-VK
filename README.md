# ZeroFG para Steam Deck · 60 FPS dinâmicos

**[Baixar o plugin para o Decky · v0.6.0-deck.17](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.17/Decky-ZeroFG-VK-v0.6.0-deck.17.zip)** · [Instalação](#como-instalar-no-steam-deck) · [Resultados dos testes](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.17/VALIDACAO.md) · [Notas e arquivos](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/tag/v0.6.0-deck.17)

Plugin experimental para Steam Deck LCD e OLED com SteamOS. Funciona com Vulkan de 64 bits, incluindo jogos que usam DXVK ou VKD3D-Proton. Baseado no [Decky-ZeroFG-VK de sherkovpt](https://github.com/sherkovpt/Decky-ZeroFG-VK/tree/869cdd18333cf9c3f59c25482f323eb2adcb665b) e no [ZeroFG 1.3.0](https://github.com/ZeroFGLabs/ZeroFG/tree/1e4b887c535d68d94051a9603026d04f60994e0b).

**Real primeiro** acompanha o jogo entre **30 e 59 FPS reais**. Aceita mudanças de taxa durante a partida. Envia o quadro atual ao driver e só depois tenta prever o movimento, quando falta um quadro para a meta de 60 FPS. A 40 FPS, por exemplo, são cerca de 20 previsões por segundo. A 50, são 10. A 59, em média uma. Ao atingir 60 reais, o jogo segue em modo nativo.

**Pré-lançamento da .17 a 60 Hz**

Com o jogo fechado, abra **… → Decky → ZeroFG · Deck → Avançado → Verificar agora**. Toque em **Atualizar para 0.6.0-deck.17** e confirme no Decky. Na .6 ou anterior, [instale o ZIP da .17](#como-instalar-no-steam-deck). Os perfis e o receptor continuam compatíveis. [Detalhes do atualizador](#como-atualizar-pelo-decky). Para voltar, reinstale o [ZIP da .16](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.16/Decky-ZeroFG-VK-v0.6.0-deck.16.zip) com o jogo fechado.

Com Real primeiro e limite de 30 ou 40 FPS, uma previsão atrasada que já terminou na GPU pode seguir ao driver pela própria thread que confirmou a conclusão, se ela for o único trabalho pendente. Após uma pausa de fila, a camada pode retomar a geração mais cedo quando os reais voltam a chegar regularmente e o driver responde rápido. A proteção por sobrecarga da GPU continua independente.

Para comparar com a .16, mantenha o mesmo trecho em 1280×800 e o mesmo perfil. Comece a 30 FPS reais. Depois teste o jogo em 1152×720 com saída de 1280×800. Reinicie o jogo a cada mudança de fila curta. O ajuste continua opcional e preserva configurações externas. A 30, com pedido de fila curta no lançamento, retorno rápido e fase estável, a camada admite até 0,75 ms de tolerância adicional na estimativa da fila, no máximo uma vez a cada oito ciclos. [Resultados e limites](VALIDACAO.md).

O receptor anterior recebe o resumo que já conhece. Para obter os motivos das omissões, o tempo de preparação e os intervalos entre reais e extras, [atualize o receptor](receiver/LEIA-ME.md#atualizar-o-receptor) antes de iniciar a sessão de teste.

**Mudanças anteriores da .16**

Quando uma previsão ainda está em andamento e o próximo real chega sem precisar de outro extra, a .16 preserva a ordem da fila e evita uma segunda espera na CPU. Em quedas para 25–26 FPS, tenta manter o real à frente da previsão se o movimento ainda for válido. Com 26 reais, o teto continua em 52 envios/s. [Resultados e limites](VALIDACAO.md).

**Limites de 30 e 40 FPS desde a .15**

A .15 prioriza **30 reais + 30 extras**. Em quedas leves até 27 reais, tenta manter o envio imediato do real. Com **40 reais + 20 extras**, usa a fase confirmada da tela para distribuir melhor as apresentações. Se o jogo cair para 35 ou 38, o agendador volta a calcular quantos extras cabem. A média de 60 envios ao driver não garante 60 quadros exibidos pelo Gamescope. [Auditoria e critérios](PLANO-0.6.0-deck.15.md) · [Comparação com a .14](VALIDACAO.md).

O [upscale automático](#upscale-automático) continua opcional. O perfil e a preferência de fila de cada jogo são preservados. O ajuste de custo vale para a sessão atual. O plugin mantém o TDP e a resolução durante a partida. A opção **FPS reais** vem em **Livre**. É possível [salvar um teto de 30 ou 40 FPS por jogo](#limite-de-fps-reais-por-jogo). **Menos de 80 ms do botão à tela é uma meta sem confirmação física.** Abaixo de 30 reais, com até um extra por real, o ZeroFG sozinho não chega a 60.

A composição confere o movimento nas bordas e preserva detalhes fixos como legendas. Com o menu Steam em foco, o plugin pode suspender as previsões até a volta ao jogo, mantendo a configuração do FSR. Veja a [pesquisa](PESQUISA-FRAMEGEN-11.md) e os [testes da versão](VALIDACAO.md).

**Real primeiro a 60 Hz**

Na .9, quando o driver está apresentando um quadro gerado, o jogo pode consultar a disponibilidade de outra imagem sem ficar preso à apresentação. Consultas com prazo limitado descontam a espera na camada. Perto dos 30 FPS estáveis, o ZeroFG também reduz o trabalho de refinamento na previsão de movimento. Em quedas bruscas usa a busca completa. [Resultados e limites da comparação com a .8](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.9/VALIDACAO.md).

O ZeroFG estima como o ritmo do jogo está mudando para escolher melhor os intervalos em que gera um quadro. Com **Real primeiro** e **FPS reais → Livre**, o limitador interno deixa de segurar o retorno ao jogo durante a geração. Se uma cópia antiga ainda ocupar o recurso necessário, o plugin pode enviar a imagem original diretamente e retomar a previsão com um novo par. Nessa situação, a sobreposição do ZeroFG pode sumir por um quadro. O limite continua ativo no modo nativo.

**O jogo continua lendo os controles no ritmo dele.** A meta é reduzir o atraso entre botão e tela para menos de 80 ms nos jogos em que houver margem. Só uma medição física pode confirmar esse resultado. No limite de 59 FPS, um quadro extra pode aumentar o tempo na fila em relação ao jogo nativo. Se a prioridade for resposta, compare a mesma cena com a geração desligada.

A previsão pode errar em viradas bruscas, objetos que aparecem de repente, textos ou miras. Se notar rastros, desligue só **Real primeiro**. A meta de 60 FPS continua ativa com interpolação convencional e retorno ao modo nativo perto da meta.

## Como instalar no Steam Deck

Feche os jogos. Se já usa o Decky-ZeroFG-VK original, anote ou salve seus ajustes antes de continuar. Este ZIP usa o mesmo identificador e substitui a outra versão. Não instale as duas em paralelo.

### 1. Baixe o plugin

1. No Deck, abra **Steam → Energia → Mudar para o modo Desktop**.
2. No navegador, [baixe Decky-ZeroFG-VK-v0.6.0-deck.17.zip](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.17/Decky-ZeroFG-VK-v0.6.0-deck.17.zip). Deixe o ZIP em **Downloads**, sem extrair. Os arquivos `Source code`, `ZeroFG-Receptor-PC` e `DeckFG-Teste` não servem para instalar o plugin.
3. Se o Decky já estiver instalado, siga para a etapa 2. Caso contrário, baixe o [instalador oficial do Decky Loader](https://github.com/SteamDeckHomebrew/decky-installer/releases/latest/download/decky_installer.desktop). Se o navegador acrescentar `.download`, remova esse sufixo. Mova `decky_installer.desktop` para a área de trabalho, abra-o e escolha a versão estável (**Latest Release**). [Instruções do Decky Loader](https://github.com/SteamDeckHomebrew/decky-loader#-installation).

Para conferir o download, salve também [SHA256SUMS.txt](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.17/SHA256SUMS.txt) na mesma pasta. Abra o terminal nessa pasta e execute `LC_ALL=C sha256sum --ignore-missing -c SHA256SUMS.txt`. Confira se o nome do ZIP do plugin aparece com `OK`. Caso a soma seja diferente, descarte o arquivo e baixe-o novamente. Essa verificação é opcional.

### 2. Instale pelo Decky

1. Volte ao **Modo Jogo**. Aperte o botão **…** à direita da tela, abra o ícone de tomada do **Decky** e selecione a engrenagem.
2. Em **Geral**, ative **Modo desenvolvedor** (*Developer mode*) nas configurações do próprio Decky.
3. Abra **Desenvolvedor → Instalar Plugin a partir de um arquivo ZIP** (*Developer → Install Plugin from ZIP File*). Selecione `/home/deck/Downloads/Decky-ZeroFG-VK-v0.6.0-deck.17.zip` e confirme.
4. Quando **ZeroFG · Deck** aparecer na lista, você já pode desligar o modo desenvolvedor.

Se preferir instalar pela opção **Instalar Plugin a partir da URL**, cole o endereço direto abaixo.

```text
https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.17/Decky-ZeroFG-VK-v0.6.0-deck.17.zip
```

### 3. Ative para um jogo

1. No painel de desempenho do Steam Deck, desative o **limitador de FPS do Steam** e configure a tela para **60 Hz**. Confira a frequência efetiva depois de mudar o limitador. Desative os outros geradores de quadros e use SDR.
2. Abra **… → Decky → ZeroFG · Deck**. Ligue **Gerar quadros** (*Generate frames*), **60 FPS dinâmicos** (*Dynamic 60 fps*) e **Real primeiro**.
3. Em **Escolher jogos**, marque um jogo local de 64 bits **sem anti-cheat**. O plugin adiciona um inicializador às opções desse jogo. Feche a lista e abra o jogo. Se já estava aberto, reinicie-o.
4. Ative **Mostrar FPS no jogo → Detalhes**. Aguarde alguns segundos em uma cena estável. Um valor como **30 → 60** indica 30 quadros do jogo e cerca de 60 enviados ao driver por segundo. Durante a previsão, o painel mostra **Real primeiro**.

A geração começa desligada em uma instalação nova. Perfis manuais antigos e os que economizam bateria preservam a escolha anterior. Confira também **Perfil para este jogo** se os ajustes gerais não tiverem efeito. A instalação de uma versão nova usa o mesmo identificador de plugin. Mantenha uma cópia dos ajustes que quiser preservar.

## Como atualizar pelo Decky

1. Se você ainda usa a .6 ou anterior, siga a [instalação por ZIP](#como-instalar-no-steam-deck) da .17. Os atalhos de versões antigas continuam apontando para seus próprios pacotes.
2. Com o jogo fechado, abra **… → Decky → ZeroFG · Deck → Avançado**. Deixe **Procurar atualizações** ligado. A busca vem ativa por padrão e respeita uma preferência antiga de desativação. Para consultar imediatamente, toque em **Verificar agora**.
3. Quando aparecer uma versão nova, toque em **Atualizar para …** no alto do painel do ZeroFG. Confirme na janela do Decky e aguarde o plugin recarregar. Se houver um jogo aberto, feche-o primeiro. Não abra outro jogo durante a instalação.
4. Confira a versão em **Avançado**, abaixo de **Reparar instalação**. Se o instalador não abrir ou a instalação falhar, use o ZIP da [página de versões](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases) pelo menu de desenvolvedor. Se necessário, reinstale a última versão que funcionava.

**Como funciona.** Cerca de 30 segundos após carregar e depois a cada hora, o plugin verifica se precisa consultar o GitHub. Pula essa etapa com um jogo aberto. Depois de uma consulta bem-sucedida, espera 24 horas para outra busca automática. Se houver falha, pode tentar de novo após uma hora. A verificação manual e a nova conferência antes da instalação não precisam aguardar esse intervalo.

A busca considera os 30 lançamentos públicos mais recentes de [lucascaetano/Decky-ZeroFG-VK](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases), incluindo pré-lançamentos com versão `X.Y.Z-deck.N`. Só aceita o ZIP exato do plugin com SHA-256 informado pelo GitHub. O ZeroFG confere novamente versão, endereço e hash antes de [pedir a instalação ao Decky](https://github.com/SteamDeckHomebrew/decky-loader/blob/main/backend/decky_loader/browser.py#L288-L304). O Decky baixa o arquivo e verifica a soma. A busca não instala nada sozinha. Não é necessário cadastrar uma loja ou uma chave do GitHub. O pedido de consulta não inclui os seus jogos ou perfis.

## Limite de FPS reais por jogo

1. Abra o jogo com **Gerar quadros** e **60 FPS dinâmicos** ligados. Para priorizar a resposta, mantenha **Real primeiro**. Deixe o limitador do Steam desligado e a tela em 60 Hz.
2. No ZeroFG, ative **Perfil para este jogo**. Logo abaixo, abra **FPS reais**. A opção só aparece com o jogo aberto e o modo dinâmico ligado.
3. Escolha **40 FPS** para tentar 40 reais + 20 gerados. Se a taxa cair com frequência para 35–38, experimente **30 FPS** para buscar 30 reais + 30 gerados com intervalos mais uniformes. A 30 FPS o jogo recebe menos oportunidades de ler os controles e o atraso pode aumentar.
4. Feche o menu e jogue por pelo menos 10 segundos. A escolha vale durante a partida e volta automaticamente nas próximas aberturas desse jogo. Para retirar o teto, escolha **Livre**.

A camada Vulkan controla o retorno ao jogo depois de encaminhar o quadro real. A tarefa que envia os extras continua independente. O teto não aumenta a taxa de um jogo mais lento. Se o jogo só sustentar 36 FPS, por exemplo, selecionar 40 deixa o ZeroFG tentar completar a partir dos 36. A geração pode reduzir o número de extras se houver pressão na GPU ou na fila. Evite combinar o teto do ZeroFG com outro limitador.

## Trails in the Sky 2nd Chapter (remake) com FPS variáveis

1. Feche o jogo e [atualize para a .17 pelo Decky](#como-atualizar-pelo-decky). O atalho `deckfg7` ainda baixa a .7. O controle **Real primeiro** aproveita a preferência já salva em **Resposta rápida a 30 FPS**.
2. Desative os limitadores do jogo e do Steam. Ligue **Gerar quadros**, **60 FPS dinâmicos** e **Real primeiro**. Ative **Perfil para este jogo** e experimente **FPS reais → 40 FPS**. Compare com **Livre** e **30 FPS** na mesma rota.
3. Abra **Mostrar FPS no jogo → Detalhes** e caminhe entre duas áreas de pesos diferentes. O primeiro número acompanha o jogo. A 37 FPS, o ZeroFG tenta acrescentar 23 quadros por segundo. A 48, tenta acrescentar 12. O painel pode continuar em **Real primeiro** mesmo quando quase todos os quadros vêm do jogo. Espere pelo menos 10 segundos com o menu fechado. Ao abrir o painel, procure **Antes do menu**. Os números indicam FPS reais e envios ao driver na última amostra completa disponível da partida. O compositor pode descartar quadros antes de exibi-los.
4. Se aparecer **Movimento simplificado**, o ZeroFG reduziu a resolução da estimativa de movimento para aliviar a GPU. Os quadros do jogo continuam na resolução escolhida. Pode haver mais rastros em detalhes pequenos. Se o custo ainda estiver um pouco alto, o plugin pode pular um quadro gerado para preservar o próximo quadro real.
5. Se ficar em 43 a 46 FPS, confira a taxa antes de abrir o menu e os motivos de perda no painel ou no diagnóstico. Se aparecer **Menu Steam**, feche o menu para retomar a geração. Para demora na exibição, confira o limitador do Steam e outros limitadores externos. Para demora da GPU, experimente ligar o upscaling no jogo com escala de **70%**, como ponto de partida sugerido pelo [Steam Deck HQ](https://steamdeckhq.com/game-reviews/steam-deck/trails-in-the-sky-2nd-chapter/). Se o próprio jogo chegar a 60, é normal o ZeroFG deixar de gerar quadros.
6. A [página do jogo no Steam](https://store.steampowered.com/app/4225980/Trails_in_the_Sky_2nd_Chapter/) indica DirectX 11. Se quiser testar uma fila menor no Proton, comece por **Fila curta no DXVK** e reinicie o jogo. Compare o mesmo trecho com a opção ligada e desligada. Para aliviar a GPU com o jogo em 1280×800, use [Upscale automático → Usar 1152×720](#upscale-automático) e reinicie.
7. Se o problema persistir, exporte o diagnóstico enquanto o aviso estiver visível. Ao pedir ajuda, basta incluir `real_fps`, `shown_fps`, `deck_mode`, `direct_reals`, `predicted_frames`, `deck_pressure`, `reduced_flow`, `generation_p95_ms`, `completion_p95_ms`, `return_p95_ms`, `layer_p95_ms` e `busy_slots`. Você também pode enviar uma foto do painel.

Os testes usam cenas sintéticas com taxas fixas e variáveis. A confirmação no remake em um Steam Deck físico ainda está pendente.

### Se não funcionar

- **O painel mostra 30 → 30.** Confira se o jogo está conectado e reinicie-o. Se aparecer uma pausa por sobrecarga, diminua os gráficos ou a resolução. Teste sem limitadores externos. Para aviso de camada ausente, use **Avançado → Reparar instalação**.
- **A imagem apresenta rastros.** Desative **Real primeiro** nesse jogo. Compare com a geração desligada se a prioridade for precisão dos controles.
- **O jogo não abre.** Desconecte-o em **Escolher jogos** e confira as opções de inicialização. Veja também [compatibilidade e reversão](#compatibilidade-e-reversão).

### Teste opcional antes de instalar

[Baixe o teste portátil](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.17/DeckFG-Teste-v0.6.0-deck.17.zip) e extraia esse ZIP separado no modo Desktop. Abra um terminal dentro de `DeckFG-Teste` e execute `python3 medir.py --limite 30 --size 1152x720 --segundos 60` para testar o teto da camada. Repita com `--limite 40`. Use `python3 medir.py --variar` para simular mudanças entre 30 e 60 FPS na mesma partida. Para comparar quatro rodadas com e sem **Real primeiro**, use `python3 medir.py --comparar 44` ou substitua 44 por uma taxa de 30 a 59. Use a tela em 60 Hz. A [cena sintética](bench/LEIA-ME.md) usa a mesma biblioteca do plugin e grava o resultado localmente.

## Ajuste recomendado

- **Tela em 60 Hz** para usar os ajustes desta versão. Deixe a frequência em automático no plugin. A opção avançada só informa a frequência à camada.
- Desative o limitador de FPS do Steam e outras formas de geração de quadros, inclusive as internas do jogo. Comece com o limite do jogo desligado. Se ele oscilar muito, teste o teto do ZeroFG em **FPS reais**.
- Use SDR e deixe algum tempo livre na GPU. Se o jogo não sustenta 30 FPS reais, reduza a resolução ou o nível de detalhe. Evite 3× e 4× se a prioridade for resposta rápida.
- Em **Perfil para este jogo**, cada título pode ter configurações próprias. Desative **60 FPS dinâmicos** para voltar aos modos automático, economia ou manual do projeto original. A troca de perfil é possível durante a partida. Reinicie para redimensionar a cadeia de imagens ao mudar para multiplicadores maiores.

### Fila curta no DXVK

Se o jogo usar DXVK, experimente **Avançado → Fila curta no DXVK** no perfil dele. O ajuste começa desligado. Reinicie o jogo sempre que mudar essa opção.
Ele solicita `dxgi.maxFrameLatency = 1` e `d3d9.maxFrameLatency = 1` pelas [opções do DXVK](https://github.com/doitsujin/dxvk/blob/master/dxvk.conf).
O jogo e o driver ainda controlam parte da fila. Compare a mesma cena com a opção ligada e desligada. Se os FPS reais caírem ou surgirem travadas, desligue-a e reinicie.

O inicializador respeita `DXVK_CONFIG`, `DXVK_CONFIG_FILE` e `dxvk.conf` no diretório de inicialização. Se encontrar um deles, mantém a configuração existente.
O ajuste só é solicitado ao iniciar com a geração e o perfil dinâmico habilitados. Não impõe um limite equivalente em Vulkan nativo ou no caminho D3D12 do VKD3D-Proton.

### Fila curta no DirectX 12

Para títulos que usam VKD3D-Proton, **Avançado → Fila curta no DirectX 12** solicita `VKD3D_SWAPCHAIN_LATENCY_FRAMES=1` ao iniciar o jogo. O ajuste é separado da opção do DXVK, vem desligado e respeita um valor definido pelo usuário. Exige que a geração e o perfil dinâmico estejam ativos no início da partida. Reinicie o jogo ao alterar a opção.

O [código do VKD3D-Proton](https://github.com/HansKristian-Work/vkd3d-proton/blob/v3.2/libs/vkd3d/swapchain.c#L1392-L1420) explica que reduzir a fila pode deixar a GPU ociosa no Deck. Compare os FPS reais na mesma cena e volte ao padrão se perder desempenho. A opção pode ter efeito diferente conforme a versão do Proton ou o próprio jogo.

### Taxas esperadas

| FPS reais sustentados | Comportamento esperado com tela a 60 Hz e folga na GPU |
|---|---|
| 60 ou mais | Até 60 reais, sem geração |
| 59 | Cerca de 1 previsão por segundo após estabilizar |
| 55 | Até 5 previsões por segundo |
| 50 | Até 10 gerados por segundo, mantendo os 50 reais |
| 45 | Até 15 gerados por segundo, mantendo os 45 reais |
| 44 | Até 16 gerados por segundo, mantendo os 44 reais |
| 40 | Até 20 gerados por segundo, mantendo os 40 reais |
| 30 | Até 30 previsões por segundo, cada uma após o quadro real |
| 24 a 29 | No máximo o dobro da taxa real |
| Abaixo de cerca de 24 | O perfil pausa a interpolação até a taxa se recuperar |

A tabela expressa metas. O custo do jogo e da interpolação, o compositor e o limite de energia afetam o resultado.
Não há garantia de 60 FPS nem de uma latência específica.

## Upscale automático

O **Upscale automático** usa o [FSR 1.0 do Gamescope](https://github.com/ValveSoftware/gamescope#options) para ampliar a imagem final. Vem desligado. A .9 permite pedir uma imagem menor ao Steam pelo painel do jogo. O plugin não edita arquivos do jogo nem muda a resolução sem a sua escolha.

1. Com o jogo aberto, ative **Perfil para este jogo** se quiser aplicar a opção só nele. Use a tela interna a 60 Hz, SDR, **Gerar quadros** e **60 FPS dinâmicos**.
2. Deixe o filtro de escala do Steam em **Linear**. Ative **Upscale automático** abaixo de **Real primeiro** e aguarde alguns segundos.
3. Se o jogo já entrega 1152×720 ou 1024×640, o filtro é automático. Se entrega 1280×800, toque em **Usar 1152×720** e reinicie o jogo. O botão só aparece quando o plugin detecta o jogo em primeiro plano na tela interna a 60 Hz e confirma a saída nativa. O pedido fica salvo nas propriedades do Steam para esse jogo e também pode afetar o uso com monitor externo.
4. Confira o tamanho da imagem no painel. **FSR selecionado** indica o pedido ao compositor. **FSR ativo** aparece após confirmação do Gamescope. Ajuste a nitidez no menu de desempenho do Steam.
5. Para desfazer, use **Restaurar resolução** no mesmo jogo e reinicie. Desligar o filtro ou remover o plugin mantém a resolução salva no Steam. Se o jogo não abrir ou se o botão estiver indisponível, entre em **Biblioteca → jogo → Propriedades → Geral → Resolução do jogo**, volte ao ajuste anterior e confira a opção de aplicar à tela interna.

O ajuste usa os [controles do Steam expostos pelo Decky](https://github.com/SteamDeckHomebrew/decky-frontend-lib/blob/main/src/globals/steam-client/App.ts). O plugin registra o ajuste anterior localmente e respeita resoluções personalizadas. Alguns clientes podem recusar 1152×720 ou não informar o estado da tela interna. Alguns jogos ignoram a resolução pedida pelo Steam. Se a imagem continuar em 1280×800, tente modo janela ou selecione 1152×720 ou 1024×640 no jogo. Diminuir apenas a escala interna pode manter a saída em 1280×800.

O plugin solicita o filtro só quando a largura **e** a altura ficam abaixo de 1280×800. Em 1280×720, por exemplo, a largura já ocupa a tela. O objetivo é recuperar nitidez em relação à ampliação linear. A imagem nativa pode preservar mais detalhes. Se o jogo já entrega a imagem ampliada para 1280×800, evite empilhar filtros.

O controle usa a consulta de frequência em segundo plano, sem outro shader na camada Vulkan. O FSR do compositor ainda usa GPU. Se o ZeroFG já ativou o FSR, uma falta pontual de imagem ou um aviso curto de fila não desligam o filtro. Se o alerta persistir por 2 segundos, ou em caso de sobrecarga de GPU ou bloqueio de apresentação, o plugin retira o filtro que ativou e espera ao menos 15 segundos sem novo aviso para tentar novamente. A preferência manual tem prioridade. Os testes de desempenho não incluem o custo do FSR no Deck.

O plugin só troca o filtro linear. Se o Steam já usa outro, mantém sua escolha. Quando o jogo fecha, perde o foco gráfico, volta à resolução nativa ou a opção é desligada, o ZeroFG tenta restaurar o filtro que alterou. Uma alteração manual detectada tem prioridade. Se o plugin ou a sessão encerrar à força, confira o filtro no Steam. O recurso depende das [propriedades de controle do Gamescope](https://github.com/ValveSoftware/gamescope/blob/master/src/steamcompmgr.cpp). Se estiver indisponível, escolha o FSR diretamente no Steam.

## Relatórios locais por jogo

O PC busca os resumos no Deck pela sua rede local. A coleta vem desligada e exige pareamento e ativação separada em cada jogo. O ZeroFG não envia esses dados ao GitHub ou ao ChatGPT.

1. Coloque o Deck e o PC na mesma rede privada de confiança. No PC, se o receptor ainda não estiver instalado, extraia o [ZIP do receptor](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.17/ZeroFG-Receptor-PC-v0.6.0-deck.17.zip) e siga o [guia para Windows](receiver/LEIA-ME.md). O plugin não instala programas no PC.
2. No Deck, toque em **… → Decky → ZeroFG · Deck → Avançado → Parear PC**. No computador, abra **Parear ZeroFG** se já tiver o atalho ou execute `python -I -B client.py pair` na pasta extraída. Digite ali o IP que aparece no Deck. O pedido expira em três minutos.
3. Confira todos os grupos do código nas duas telas. Toque em **Os códigos são iguais** somente se coincidirem. Em caso de diferença, cancele. Aguarde a confirmação no PC. Mantenha o receptor em execução ou use a inicialização automática se já estiver configurada.
4. Abra o Trails e ligue **Avançado → Relatórios deste jogo**. No primeiro teste, ative apenas no Trails para facilitar a análise. O pareamento sozinho não liga a coleta.
5. Jogue por alguns minutos. O Deck fecha cada relatório com 150 amostras válidas (cerca de cinco minutos), quando deixa de receber dados ou ao mudar de jogo. O PC consulta o Deck a cada 45 segundos. Veja os contadores no painel e abra **Resultados ZeroFG** ou `dados/resumo.json` no PC. Para comparar o efeito de um ajuste, faça uma partida por configuração, mantendo o mesmo percurso.

O [receptor .13](receiver/LEIA-ME.md) separa envios úteis, cópias por falha, lacunas, pausas, recuperação e custo de GPU por faixa de FPS. Janelas que incluem o menu ficam fora das estatísticas da partida. A exibição dos extras continua desconhecida quando só há confirmações dos reais. Os receptores .10 a .12 podem receber o subconjunto que já conhecem. A atualização pelo Decky só atualiza o plugin.

O plugin aproveita o status da camada durante o jogo, normalmente a cada dois segundos. Inclui FPS reais e enviados, tempos internos, pausas, descartes observados, consumo quando disponível, resolução, frequência e estados do FSR e de filas. Separa as amostras de 28 a menos de 33 FPS. Cada relatório tem um número aleatório para evitar duplicatas e a versão do plugin. O identificador do jogo fica no Deck para controlar o consentimento. Nomes, conta Steam, comandos, capturas, arquivos de configuração, caminhos e registros brutos ficam fora dos relatórios. O diagnóstico manual anterior é separado e contém mais informações.

O Deck guarda até 48 relatórios pendentes. A fila descarta o mais antigo quando enche. A desativação apaga os pendentes daquele jogo. **Desparear PC** apaga a fila inteira e todas as autorizações no Deck. Não apaga arquivos já salvos no PC. O receptor mantém até mil relatórios por até 30 dias, com limpeza enquanto estiver funcionando. Uma interrupção pode perder as amostras ainda em memória.

A conexão usa TCP 39761, IPv4 privado na mesma sub-rede e TLS. O PC inicia a conexão e apresenta seu certificado. Nenhuma porta precisa ser encaminhada no roteador. Se o IP do Deck mudar, repita o pareamento. O [guia do receptor](receiver/LEIA-ME.md) explica como parar a coleta e lidar com os arquivos locais.

## Leitura das métricas

- **40 → 60 FPS** indica quantos quadros chegaram do jogo e quantos foram enviados com sucesso ao driver por segundo. O compositor pode exibir menos.
- **Envio p95** no painel e **P95** na sobreposição medem, nos quadros reais processados pelo perfil, o tempo entre a entrada na camada em `vkQueuePresentKHR` e a chamada ao driver. Em 95% das amostras do intervalo o tempo ficou até esse valor. A interpolação espera a GPU terminar o quadro intermediário. A previsão entrega o pedido de exibição ao driver com um semáforo Vulkan. O driver ainda precisa aguardar o fim da renderização e da cópia antes de exibir o quadro.
- **Real primeiro** (`predict`) indica que o agendador prioriza o quadro do jogo. O modo `fill` usa interpolação entre quadros reais. O painel mostra o modo ao fim de cada intervalo. O diagnóstico registra em `direct_reals` quantos quadros reais seguiram sem espera da CPU pelo fim da cópia e em `predicted_frames` quantas previsões o driver aceitou. Perto de 59 FPS, algumas janelas podem ter zero previsões.
- **Pulados** conta tentativas de preenchimento descartadas. Os intervalos preenchidos intencionalmente só por um quadro real ficam fora dessa contagem.
- **Antes do menu** mostra os números anteriores à pausa do menu Steam, quando há uma amostra recente. Sem essa amostra, o painel informa a pausa e omite os números. Feche o menu para voltar a gerar quadros.
- **Nativo** indica que só quadros reais estão sendo enviados. O painel distingue a taxa normal, a preparação dos shaders, a taxa de entrada muito baixa e a causa da pausa. A retomada é automática.
- Em **Avançado → Exportar diagnóstico**, o arquivo `~/zerofg-diagnostics.txt` traz `real_fps`, `shown_fps`, `target_fps`, `deck_mode` e `submit_p95_ms`. O campo `return_p95_ms` mede até o retorno da chamada ao driver, incluindo eventuais bloqueios. O campo `hold_p95_ms` isola a espera desde que a camada observou a conclusão da GPU. Os envios diretos usam semáforo e contam como zero de espera após a cópia. Quando disponível, `display_p95_ms` mede da entrada na camada até a confirmação de apresentação com `VK_KHR_present_wait` ou `present_wait2`.
- `generation_p95_ms` mede o trecho de geração com os relógios da GPU, quando disponíveis. `completion_p95_ms` inclui também a espera pelo jogo, pela fila e pela confirmação de conclusão na CPU. Não some os dois valores. `deck_pressure` indica o motivo da pausa, quando houver. Os valores possíveis são `gpu` (geração cara), `queue` (acúmulo ou espera de conclusão), `display` (demora na apresentação) e `image` (falta de imagem extra).
- `layer_p95_ms` mede o tempo na chamada de apresentação da camada até o fim do controle de ritmo, antes de gravar o diagnóstico. Inclui a espera do limitador quando ele está ativo. Pode haver trabalho assíncrono depois disso. `busy_slots` conta quadros enviados sem cópia porque um recurso ainda estava ocupado. Esses campos não medem o tempo do botão à tela.
- Zero nos tempos pode significar ausência de amostras. Os percentis são calculados por janela de cerca de um segundo. As linhas `deck` do registro consolidam dez janelas e mostram os maiores p95 de envio, retorno, espera após a conclusão, confirmação de apresentação, geração e conclusão. O campo legado `latency_ms` é uma previsão do agendador. O diagnóstico contém nomes de jogos, perfis e informações do aparelho. Revise-o antes de compartilhar.

Esses tempos não incluem a leitura do controle nem medem a luz do painel. Para medir o atraso de ponta a ponta, filme o botão e a tela juntos em alta velocidade.
Compare o mesmo trecho do jogo, com os mesmos gráficos, frequência, limite de energia e taxa de FPS reais. Repita pelo menos 30 vezes por ajuste, com a geração desligada, com interpolação e com **Real primeiro**.
Conte os quadros entre o acionamento e o primeiro efeito visível. Multiplique por 1000 e divida pelos FPS da câmera para obter milissegundos. Compare a mediana e o p95. A 240 quadros por segundo, cada intervalo da gravação vale cerca de 4,17 ms. Uma reação em 19 intervalos corresponde a cerca de 79 ms. A filmagem inclui incerteza sobre o instante de acionamento e a posição da resposta na tela.

## Compatibilidade e reversão

- Não use em jogos com anti-cheat. A camada é carregada no processo do jogo.
- OpenGL, Vulkan de 32 bits, HDR e aplicativos Flatpak não são suportados. Textos e HUD podem apresentar artefatos.
- Se a imagem falhar, experimente **Modo de compatibilidade**. Se o jogo não iniciar, desconecte-o em **Escolher jogos** ou use temporariamente `DISABLE_ZEROFG_VK=1 %command%` nas opções de inicialização.
- Se usar o plugin Decky Launch Options, prefira a versão 1.19.0 ou mais recente. Em caso de conflito, verifique se a opção original contém uma entrada duplicada `.dlo/run`.
- Para reverter, desative a geração, use **Desconectar todos** e remova o plugin pelo Decky. Se desejar a versão original, instale o [ZIP oficial](https://github.com/sherkovpt/Decky-ZeroFG-VK/releases).
  Ao remover o plugin sem desconectar os jogos, o inicializador permanece na pasta pessoal para que as opções de inicialização continuem válidas.

## Implementação

O controlador em [deck_pacer.h](layer/src/deck_pacer.h) observa os últimos oito intervalos reais. Na fronteira entre 59 e 60 FPS, usa também a média de até oito janelas de 24 intervalos. Limites distintos de entrada e saída evitam alternar o modo a cada pequena oscilação.
Perto da meta o jogo segue diretamente para o driver. Nos demais casos, o relógio de saída reserva uma ou duas posições por par.
O perfil consulta a frequência informada pelo Gamescope e usa 60 se ela for desconhecida. Não introduz atrasos aleatórios para sondar a tela.

Em Livre, a previsão normalmente requer um período de saída de até 17 ms e pelo menos sete dos últimos oito intervalos entre 13,5 e 40 ms, incluindo o atual. A média dos intervalos válidos deve ser de até 35 ms para entrar e até 36,5 ms para continuar. Essa tolerância cobre 29,97 FPS e pequenas quedas. A média completa controla quantos quadros extras cabem na saída. O caminho direto continua disponível quando o movimento fica incerto. O controlador evita prever através de uma travada e volta a usar o próximo par seguro.

Nesse modo, a fila recebe, em ordem, a cópia do quadro real, o pedido de apresentação do real e o trabalho de previsão. Um semáforo por imagem protege a exibição do real. A busca da imagem extra e a preparação dos comandos de previsão só começam depois de apresentar o real ao driver. Se a chamada voltar após o prazo da previsão, a camada descarta a previsão antes de adquirir outra imagem. Em Livre, o prazo da previsão usa metade da média dos dois últimos intervalos reais quando ambos são válidos e diferem em até 2,5 ms. Em uma mudança maior, usa metade do último intervalo. O limite é um período de saída. Uma correção de até um quarto desse prazo compensa o tempo de envio. O quadro real segue direto também quando não há quadro extra para o intervalo. O [shader de previsão](layer/shaders/deck_predict.comp) usa o fluxo óptico dos dois últimos quadros reais, limita o avanço a 55% do deslocamento e preserva a imagem atual em cortes ou regiões de baixa confiança. O histórico contém apenas imagens do jogo.

**Com teto individual e Real primeiro a 60 Hz**, a camada usa a cadência medida junto com a configuração. A 30, quando os intervalos confirmam a relação 2×, reserva uma posição para o extra e compensa até 0,9 ms de atraso acumulado em quatro intervalos. Mantém a previsão em meio passo quando os três últimos intervalos ficam a até 0,75 ms de dois ciclos. Assim, pequenas correções de horário não alteram a posição prevista. A .16 aceita média útil até 40 ms nos dois tetos e conserva o limite de 40 ms por par para previsão. Depois de uma travada com retorno curto, dois intervalos novos semelhantes podem recuperar a previsão com quatro a seis amostras válidas entre as últimas oito na .17. Mantém as proteções de fila e de GPU.

A 40, dois reais ocupam 50 ms e dividem três ciclos de tela. Próximo de 25 ms de média, a camada divide o tempo que resta do par depois da chegada anterior. Se a fase está confirmada, a fila tem folga e o driver responde rápido, pode terminar a espera do jogo até 1,15 ms antes no intervalo sem extra. Mantém o próximo prazo absoluto. Se chegarem intervalos curtos e longos reconhecidos, escolhe um ciclo para o envio do extra e preserva o horizonte de movimento curto. O limite de 55% continua valendo. Sem confirmação da fase, a antecipação fica desativada e a previsão usa meio passo quando os três últimos intervalos estão a até 0,75 ms de 25 ms.

O teto de 40 permite reduzir de quatro para três passos perto do prazo se duas das três medições de GPU atingirem 10 ms com tempos válidos de conclusão. O motor preserva a busca completa na primeira previsão e verifica o histórico de cada par. O envio isolado com folga pode usar a tolerância de GPU existente até uma média de 25,25 ms por real. A versão mantém o shader de composição da .14. A alternativa testada perdeu desempenho sob carga em 1152×720 no renderizador por software.

O [caminho Vulkan](layer/src/swapchain.cpp) pede duas imagens extras na criação, mantém três imagens de histórico e limita a dois os trabalhos em voo na camada.
Na .16, um real sem extra nem espera planejada pode seguir atrás de um único trabalho de geração pendente. O pedido de apresentação respeita o semáforo da cópia. A camada verifica a conclusão antes de reutilizar os recursos. A 40 FPS, quando a fase da tela está estável, a camada considera o atraso curto desse real ao decidir se cabe o próximo extra. A margem total dessa decisão fica limitada a um quarto de ciclo. O ajuste não altera o prazo do real nem cancela uma decisão de esvaziar a fila.
Os shaders começam a ser preparados em segundo plano quando o jogo precisa de interpolação. O jogo continua enviando quadros reais durante essa etapa. O driver ainda pode fazer trabalho adicional na primeira execução.
A tentativa de adquirir uma imagem para o quadro gerado usa tempo de espera zero. Se faltar imagem, a prioridade é o quadro real. Na interpolação, uma única cópia real anterior pode continuar em voo, sempre em ordem. Uma previsão nunca ultrapassa um quadro pendente.
Quando a fila Vulkan oferece contadores de tempo, a camada mede o custo do quadro gerado na GPU depois da cópia do quadro real. Antes, o tempo até a confirmação de conclusão podia incluir trabalho do próprio jogo e disparar uma pausa mesmo com a geração rápida. Sem uma medição válida, a camada continua usando o tempo total como proteção.
A 60 Hz, o orçamento normal de geração é de 16,7 ms. A partir de 40 FPS reais, uma geração isolada pode usar até 1,25 período se o custo tiver sido medido, não houver indícios de fila e a conclusão ocorrer com mais de 2 ms de folga em relação ao último intervalo real e à média recente. É preciso ter passado pelo menos dois períodos desde a geração anterior. Essa tolerância não acrescenta espera nem se aplica à previsão de 30 FPS.

A proteção pausa a geração após três violações consecutivas do orçamento ou de um limite de conclusão de dois períodos mais 4 ms. Também pausa se o tempo até o retorno da apresentação do quadro real ultrapassar esse limite três vezes seguidas, ou se faltarem recursos ou prazo para seis tentativas de preenchimento. Descartes intencionais para reduzir a fila e variações isoladas no ritmo de entrada ficam fora da contagem de indisponibilidade.
Se três gerações seguidas ultrapassarem o orçamento segundo os contadores da GPU, o ZeroFG tenta reduzir em um nível a grade de movimento. A 1280×800, ela passa de 320×200 para 160×100. Os quadros reais e a saída mantêm a resolução original. O modo de recuperação aparece como **Movimento simplificado** no painel e `reduced_flow: true` no diagnóstico. A preparação acontece em segundo plano durante a pausa. Se a alocação falhar, o motor anterior continua disponível.

A redução da grade está disponível em imagens de até 1600 pixels de largura. Uma espera pela fila ou pela apresentação, sozinha, preserva o detalhe do movimento. Com a grade reduzida, após 240 previsões medidas com GPU até 6 ms e conclusão até 13,5 ms, o motor pode preparar a grade completa em segundo plano. Mantém a grade corrente até poder trocar com segurança. Há um intervalo mínimo de 60 segundos entre tentativas de restauração.

Na grade normal, cinco amostras seguidas de pelo menos 11,5 ms de GPU liberam três passos nos pares estáveis que antes usavam quatro. A busca volta ao normal após 48 amostras de até 8 ms. A cerca de 30 FPS estáveis, dois passos continuam tendo prioridade. A ausência de medições não autoriza uma redução.

Quando o driver e o formato RGBA8 permitem, a previsão escreve na imagem final sem passar pela cópia de saída. Os outros formatos seguem o caminho anterior. A compilação em segundo plano pode reutilizar até 8 MiB de dados do driver em `~/.cache/decky-zerofg-vk/pipeline-12.bin`. Dispositivo, versão do driver, identificador, tamanho e integridade são conferidos. O arquivo é opcional e pode ser removido com os jogos fechados.

No painel interno a 60 Hz, o plugin acompanha eventos de foco do Gamescope. Aguarda 250 ms de foco confirmado do Steam antes de suspender novas previsões. O jogo continua entregando quadros reais. A indicação local expira em até 1,5 s se o monitor parar de responder. Ao retornar, a previsão começa com um novo par de reais. Sem sinal confiável, a geração segue normal.

Com a grade reduzida, o controlador também verifica a folga quando a entrada oscila abaixo de 40 FPS. Se duas gerações seguidas custarem um pouco mais que um período e terminarem com mais de 2 ms de folga, ele pode omitir o preenchimento adjacente. O quadro real segue sem espera programada. A próxima geração ainda precisa terminar no orçamento ou atender à regra de preenchimento isolado. Nessa condição, duas confirmações de exibição demoradas já permitem pular um preenchimento para reduzir a fila. A previsão perto de 30 FPS continua com o limite de um período.

As novas tentativas aguardam 1, 2, 4 e até 8 segundos. Em caso de pequeno excesso medido na GPU sem travamento ou indícios de fila, o intervalo fica limitado a 2 segundos. Atingir a meta com quadros reais encerra a pausa da GPU. Uma falha na apresentação ou na fila mantém a proteção. Quando há confirmação de apresentação, três sinais de fila longa permitem descartar um preenchimento para reduzi-la.
Em **Real primeiro** a 60 Hz, o agendador estima a tendência dos últimos oito intervalos válidos. Com a tendência quase estável, se um dos dois últimos intervalos ficar abaixo da média e o outro atingir ou superar a média, com desvio de 0,4 a 1,5 ms no mais recente, a estimativa do próximo intervalo compensa metade desse desvio. Quando a diferença entre intervalos consecutivos passa de 4 ms, usa os dados após a mudança se houver confirmações estáveis. Sem essa referência, usa uma estimativa conservadora. Quando o painel e a meta têm o mesmo período, quatro intervalos consecutivos de confirmação compatíveis com a frequência do painel ativam `phase_locked`. Com a referência ativa, a margem inicial de 4,5 ms pode cair até 2,5 ms. O cálculo usa a segunda confirmação mais rápida mais 1,25 ms de folga. Após um aumento por pressão na fila, a redução fica suspensa até reiniciar a referência. O ajuste desloca a decisão de preencher uma lacuna em até 0,4 ms por quadro real. Não acrescenta espera para enviar o quadro real. Uma quebra de ritmo ou a falta de confirmações por mais de quatro períodos desativa a referência. Com confirmações estáveis e uma proporção fracionária, três atrasos nas últimas seis observações permitem aliviar a fila, mesmo quando só os quadros alternados atrasam.

Mesmo sem confirmação da tela, o controlador estima a ocupação mínima de uma fila FIFO pelos instantes de envio e a frequência do painel. Se uma rajada de quadros indicar atraso, pode omitir uma previsão sem tentar recuperá-la depois. Essa estimativa não mede a imagem exibida.
O limite de FPS atua depois do envio do quadro do jogo. O aplicativo, o driver e o compositor ainda podem ter suas próprias filas.

## Compilar e testar

Em Linux x86-64 ou WSL com Git, curl, Python 3 e Node 24 ou superior, execute os comandos na raiz. O script baixa versões fixadas do Zig, glslang, ZeroFG e dos cabeçalhos Vulkan. O ZIP inclui o shader compilado.

```sh
bash scripts/build-layer.sh
npm ci && npm run check && npm test && npm run build
python3 scripts/package.py
# Opcional, para produzir também o ZIP de teste no aparelho
bash scripts/build-layer.sh --benchmark
python3 scripts/package.py --benchmark build/benchmark/scene
# Receptor de PC opcional
python3 scripts/package_receiver.py
```

O ZIP fica em `out/`. Para os testes de integração use o Vulkan Loader, lavapipe e as camadas de validação Khronos.

```sh
python3 -m unittest discover tests
python3 -m unittest discover layer/tests
bash scripts/build-layer.sh --test
python3 layer/tests/run.py build/test --only deck --keep build/deck-traces
python3 layer/tests/run.py build/test --only deck-varying
python3 layer/tests/run.py build/test --only deck-60-slot
python3 layer/tests/run.py build/test --only deck-30-acquire
python3 layer/tests/run.py build/test --only deck-varying-recover
python3 layer/tests/run.py build/test --only deck-varying-cost
python3 layer/tests/run.py build/test --validation /usr/share/vulkan/explicit_layer.d
python3 layer/tests/run.py build/test
python3 tests/e2e.py build/test/test_game
python3 tests/e2e.py build/test/test_game --toggle-prediction
python3 tests/e2e.py build/test/test_game --dynamic-44 --toggle-prediction
```

Se o manifesto do lavapipe tiver outro nome, passe `--icd /caminho/do/lvp_icd.json` a `run.py`.
Se o driver da CPU for lento, o relógio de teste permite estender cada segundo simulado. Em um servidor X virtual de 24 bits alguns formatos de 10 bits ficam indisponíveis. Repita-os com 30 bits.

```sh
xvfb-run -a python3 layer/tests/run.py build/test --x11 --time-scale 3 --keep build/traces
for caso in x2-10bit deck-10bit deck-predict-10bit
do
  xvfb-run -a -s "-screen 0 1024x768x30 -nolisten tcp" python3 layer/tests/run.py build/test --x11 --time-scale 3 --only "$caso"
done
```

Para checar a sincronização, acrescente `--validation /usr/share/vulkan/explicit_layer.d` às chamadas de `run.py`. Ajuste o caminho para o manifesto instalado. Para reproduzir os testes, use o carregador Vulkan e as camadas Khronos 1.4.370. Há uma [correção de rastreamento de apresentação](https://github.com/KhronosGroup/Vulkan-ValidationLayers/pull/13248) posterior à versão 1.4.363. Isso se aplica à bancada de desenvolvimento. O plugin não exige instalar um SDK no Deck.
O teste `tests/e2e.py` usa a biblioteca de lançamento em tempo real. A opção `--overload` testa a recuperação de um driver que demora entre 16,7 e 25 ms para interpolar, mudando a frequência informada de 60 para 40 Hz. Não há escala de tempo no plugin ou no teste portátil.
O teste lógico inclui taxas fracionárias, variações de tempo de quadro, retorno ao modo nativo, sobrecarga, fila e pausas.
O teste Vulkan usa um jogo sintético e uma tela simulada. Seu desempenho em CPU não prevê o desempenho da APU do Steam Deck.

## Créditos e licença

Derivado de [sherkovpt/Decky-ZeroFG-VK](https://github.com/sherkovpt/Decky-ZeroFG-VK) 0.4.1.
Motor [ZeroFG](https://github.com/ZeroFGLabs/ZeroFG) de hy300leosquizz e colaboradores.
O projeto original também credita Decky Loader, ArmadaOS, lsfg-vk e decky-lsfg-vk.
Esta é uma versão independente. [Licença Apache 2.0](LICENSE) e [avisos de terceiros](THIRD_PARTY_NOTICES.md).
