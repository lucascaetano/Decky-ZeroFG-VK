# ZeroFG para Steam Deck · 60 FPS dinâmicos

**[Baixar o plugin para o Decky · v0.6.0-deck.3](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.3/Decky-ZeroFG-VK-v0.6.0-deck.3.zip)** · [Instalação](#como-instalar-no-steam-deck) · [Resultados dos testes](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.3/VALIDACAO.md) · [Notas e arquivos](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/tag/v0.6.0-deck.3)

Plugin experimental para Steam Deck LCD e OLED com SteamOS. Funciona com Vulkan de 64 bits, incluindo jogos que usam DXVK ou VKD3D-Proton. Baseado no [Decky-ZeroFG-VK de sherkovpt](https://github.com/sherkovpt/Decky-ZeroFG-VK/tree/869cdd18333cf9c3f59c25482f323eb2adcb665b) e no [ZeroFG 1.3.0](https://github.com/ZeroFGLabs/ZeroFG/tree/1e4b887c535d68d94051a9603026d04f60994e0b).

Perto de **30 FPS reais estáveis**, a opção **Resposta rápida a 30 FPS** envia o quadro do jogo ao driver antes de pedir à GPU que estime o movimento para o próximo intervalo de 16,7 ms. A 40, 44, 45 ou 50 FPS, o perfil preserva os quadros reais e interpola só os que faltam para chegar a 60. Perto de 60, a geração para.

**O jogo continua lendo os controles no ritmo dele.** A previsão pode errar em viradas bruscas, objetos que aparecem de repente, textos ou miras. Desative só **Resposta rápida a 30 FPS** se notar rastros ou distorções. O alvo dinâmico de 60 FPS continua ativo com interpolação. Ainda falta medir o atraso entre botão e tela em um Steam Deck físico.

## Como instalar no Steam Deck

Feche os jogos. Se já usa o Decky-ZeroFG-VK original, anote ou salve seus ajustes antes de continuar. Este ZIP usa o mesmo identificador e substitui a outra versão. Não instale as duas em paralelo.

### 1. Baixe o plugin

1. No Deck, abra **Steam → Energia → Mudar para o modo Desktop**.
2. No navegador, [baixe Decky-ZeroFG-VK-v0.6.0-deck.3.zip](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.3/Decky-ZeroFG-VK-v0.6.0-deck.3.zip). Deixe o ZIP em **Downloads**, sem extrair. Os arquivos `Source code` e `DeckFG-Teste` não servem para instalar o plugin.
3. Se o Decky já estiver instalado, siga para a etapa 2. Caso contrário, baixe o [instalador oficial do Decky Loader](https://github.com/SteamDeckHomebrew/decky-installer/releases/latest/download/decky_installer.desktop). Se o navegador acrescentar `.download`, remova esse sufixo. Mova `decky_installer.desktop` para a área de trabalho, abra-o e escolha a versão estável (**Latest Release**). [Instruções do Decky Loader](https://github.com/SteamDeckHomebrew/decky-loader#-installation).

Para conferir o download, salve também [SHA256SUMS.txt](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.3/SHA256SUMS.txt) na mesma pasta. Abra o terminal nessa pasta e execute `LC_ALL=C sha256sum --ignore-missing -c SHA256SUMS.txt`. Confira se o nome do ZIP do plugin aparece com `OK`. Caso a soma seja diferente, descarte o arquivo e baixe-o novamente. Essa verificação é opcional.

### 2. Instale pelo Decky

1. Volte ao **Modo Jogo**. Aperte o botão **…** à direita da tela, abra o ícone de tomada do **Decky** e selecione a engrenagem.
2. Em **Geral**, ative **Modo desenvolvedor** (*Developer mode*) nas configurações do próprio Decky.
3. Abra **Desenvolvedor → Instalar Plugin a partir de um arquivo ZIP** (*Developer → Install Plugin from ZIP File*). Selecione `/home/deck/Downloads/Decky-ZeroFG-VK-v0.6.0-deck.3.zip` e confirme.
4. Quando **ZeroFG · Deck** aparecer na lista, você já pode desligar o modo desenvolvedor.

Se preferir instalar pela opção **Instalar Plugin a partir da URL**, cole o endereço direto abaixo.

```text
https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.3/Decky-ZeroFG-VK-v0.6.0-deck.3.zip
```

### 3. Ative para um jogo

1. No painel de desempenho do Steam Deck, desative o **limitador de FPS do Steam** e, se possível, use **60 Hz**. Se o OLED voltar a 90 Hz ao desligar o limitador, pode deixá-lo em 90 Hz. O plugin continuará mirando 60 FPS. Desative os outros geradores de quadros e use SDR.
2. Abra **… → Decky → ZeroFG · Deck**. Ligue **Gerar quadros** (*Generate frames*), **60 FPS dinâmicos** (*Dynamic 60 fps*) e **Resposta rápida a 30 FPS**.
3. Em **Escolher jogos**, marque um jogo local de 64 bits **sem anti-cheat**. O plugin adiciona um inicializador às opções desse jogo. Feche a lista e abra o jogo. Se já estava aberto, reinicie-o.
4. Ative **Mostrar FPS no jogo → Detalhes**. Aguarde alguns segundos em uma cena estável. Um valor como **30 → 60** indica 30 quadros do jogo e cerca de 60 enviados ao driver por segundo. Durante a previsão, o painel mostra **Real primeiro**.

A geração começa desligada em uma instalação nova. Perfis manuais antigos e os que economizam bateria preservam a escolha anterior. Confira também **Perfil para este jogo** se os ajustes gerais não tiverem efeito. Para atualizar esta edição, instale o ZIP da nova versão pelo mesmo menu. O atualizador do projeto original está desativado.

### Trails in the Sky 2nd Chapter (remake) com FPS variáveis

1. Feche o jogo e instale o ZIP **v0.6.0-deck.3** pelo menu do Decky. Se você usou o endereço curto com final `deckfg60`, ele baixa a versão anterior.
2. Deixe o FPS do jogo livre e desligue o limitador do Steam. Ligue **Gerar quadros**, **60 FPS dinâmicos** e **Resposta rápida a 30 FPS**. Confira o **Perfil para este jogo**. Não precisa travar em 30 ou 44 FPS.
3. Abra **Mostrar FPS no jogo → Detalhes** e caminhe entre duas áreas de pesos diferentes. O primeiro número acompanha o jogo. A 37 FPS, o ZeroFG tenta acrescentar 23 quadros por segundo. A 48, tenta acrescentar 12. Perto de 60, ele deixa de gerar e volta a fazê-lo quando a taxa cai. **Real primeiro** só aparece com a entrada estável perto de 30 FPS.
4. Se aparecer **Movimento simplificado**, o ZeroFG reduziu a resolução da estimativa de movimento para aliviar a GPU. Os quadros do jogo continuam na resolução escolhida. Pode haver mais rastros em detalhes pequenos. Se o custo ainda estiver um pouco alto, o plugin pode pular um quadro gerado para preservar o próximo quadro real.
5. Se a pausa voltar, leia o motivo no painel. Para demora na exibição, confira o limitador do Steam e outros limitadores externos. Para demora da GPU, experimente ligar o upscaling no jogo com escala de **70%**, como ponto de partida sugerido pelo [Steam Deck HQ](https://steamdeckhq.com/game-reviews/steam-deck/trails-in-the-sky-2nd-chapter/). Se o próprio jogo chegar a 60, é normal o ZeroFG deixar de gerar quadros.
6. A [página do jogo no Steam](https://store.steampowered.com/app/4225980/Trails_in_the_Sky_2nd_Chapter/) indica DirectX 11. Se quiser testar uma fila menor no Proton, comece por **Fila curta no DXVK** e reinicie o jogo. Deixe essa opção desligada durante o primeiro teste da correção.
7. Se o problema persistir, exporte o diagnóstico enquanto o aviso estiver visível. Ao pedir ajuda, basta incluir `real_fps`, `shown_fps`, `deck_pressure`, `reduced_flow`, `generation_p95_ms`, `completion_p95_ms` e `return_p95_ms`. Você também pode enviar uma foto do painel.

Os testes usam cenas sintéticas com taxas fixas e variáveis. A confirmação no remake em um Steam Deck físico ainda está pendente.

### Se não funcionar

- **O painel mostra 30 → 30.** Confira se o jogo está conectado e reinicie-o. Se aparecer uma pausa por sobrecarga, diminua os gráficos ou a resolução. Teste sem limitadores externos. Para aviso de camada ausente, use **Avançado → Reparar instalação**.
- **A imagem apresenta rastros.** Desative **Resposta rápida a 30 FPS** nesse jogo. Compare com a geração desligada se a prioridade for precisão dos controles.
- **O jogo não abre.** Desconecte-o em **Escolher jogos** e confira as opções de inicialização. Veja também [compatibilidade e reversão](#compatibilidade-e-reversão).

### Teste opcional antes de instalar

[Baixe o teste portátil](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.3/DeckFG-Teste-v0.6.0-deck.3.zip) e extraia esse ZIP separado no modo Desktop. Abra um terminal dentro de `DeckFG-Teste` e execute `python3 medir.py --variar` para simular mudanças entre 30 e 60 FPS na mesma partida. Para comparar a resposta rápida ligada e desligada em quatro rodadas a 30 FPS, use `python3 medir.py --comparar-30` com a tela em 60 Hz. A [cena sintética](bench/LEIA-ME.md) usa a mesma biblioteca do plugin e grava o resultado localmente.

## Ajuste recomendado

- **Tela em 60 Hz** nos dois modelos para a cadência mais uniforme. No OLED a 90 Hz a meta continua em 60, com intervalos desiguais de uma e duas atualizações. Abaixo de 60 Hz a meta acompanha a tela. Deixe a frequência em automático no plugin. A opção avançada só informa a frequência à camada.
- Desative o limitador de FPS do Steam e outras formas de geração de quadros, inclusive as internas do jogo. Comece com o limite do jogo desligado. Se ele oscilar muito, compare com um limite estável dentro do próprio jogo.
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
| 60 ou mais | Até 60 reais, sem interpolação |
| 50 | Até 10 gerados por segundo, mantendo os 50 reais |
| 45 | Até 15 gerados por segundo, mantendo os 45 reais |
| 44 | Até 16 gerados por segundo, mantendo os 44 reais |
| 40 | Até 20 gerados por segundo, mantendo os 40 reais |
| 30 estáveis | Real primeiro, seguido de uma previsão se a opção estiver ativa |
| 24 a 29 | No máximo o dobro da taxa real |
| Abaixo de cerca de 24 | O perfil pausa a interpolação até a taxa se recuperar |

A tabela expressa metas. O custo do jogo e da interpolação, o compositor e o limite de energia afetam o resultado.
Não há garantia de 60 FPS nem de uma latência específica.

## Leitura das métricas

- **40 → 60 FPS** indica quantos quadros chegaram do jogo e quantos foram enviados com sucesso ao driver por segundo. O compositor pode exibir menos.
- **Envio p95** no painel e **P95** na sobreposição medem, nos quadros reais processados pelo perfil, o tempo entre a entrada na camada em `vkQueuePresentKHR` e a chamada ao driver. Em 95% das amostras do intervalo o tempo ficou até esse valor. A interpolação espera a GPU terminar o quadro intermediário. A previsão entrega o pedido de exibição ao driver com um semáforo Vulkan. O driver ainda precisa aguardar o fim da renderização e da cópia antes de exibir o quadro.
- **Real primeiro** indica previsão ativa (`predict`). O modo `fill` é a interpolação convencional entre quadros reais. Se a taxa variar ou a GPU não oferecer o recurso, a opção pode continuar ligada enquanto a previsão fica inativa.
- **Pulados** conta tentativas de preenchimento descartadas. Os intervalos preenchidos intencionalmente só por um quadro real ficam fora dessa contagem.
- **Nativo** indica que só quadros reais estão sendo enviados. O painel distingue a taxa normal, a preparação dos shaders, a taxa de entrada muito baixa e a causa da pausa. A retomada é automática.
- Em **Avançado → Exportar diagnóstico**, o arquivo `~/zerofg-diagnostics.txt` traz `real_fps`, `shown_fps`, `target_fps`, `deck_mode` e `submit_p95_ms`. O campo `return_p95_ms` mede até o retorno da chamada ao driver, incluindo eventuais bloqueios. O campo `hold_p95_ms` isola a espera desde que a camada observou a conclusão da GPU. Os envios diretos usam semáforo e não têm essa amostra. Quando disponível, `display_p95_ms` mede da entrada na camada até a confirmação de apresentação com `VK_KHR_present_wait` ou `present_wait2`.
- `generation_p95_ms` mede o trecho de geração com os relógios da GPU, quando disponíveis. `completion_p95_ms` inclui também a espera pelo jogo, pela fila e pela confirmação de conclusão na CPU. Não some os dois valores. `deck_pressure` indica o motivo da pausa, quando houver. Os valores possíveis são `gpu` (geração cara), `queue` (acúmulo ou espera de conclusão), `display` (demora na apresentação) e `image` (falta de imagem extra).
- Zero nos tempos pode significar ausência de amostras. Os percentis são calculados por janela de cerca de um segundo. As linhas `deck` do registro consolidam dez janelas e mostram os maiores p95 de envio, retorno, espera após a conclusão, confirmação de apresentação, geração e conclusão. O campo legado `latency_ms` é uma previsão do agendador. O diagnóstico contém nomes de jogos, perfis e informações do aparelho. Revise-o antes de compartilhar.

Esses tempos não incluem a leitura do controle nem medem a luz do painel. Para medir o atraso de ponta a ponta, filme o botão e a tela juntos em alta velocidade.
Compare o mesmo trecho do jogo, com os mesmos gráficos, frequência, limite de energia e taxa de FPS reais. Repita pelo menos 30 vezes por ajuste, com a geração desligada, com interpolação e com resposta rápida.
Conte os quadros entre o acionamento e o primeiro efeito visível. Multiplique por 1000 e divida pelos FPS da câmera para obter milissegundos. Compare a mediana e o p95.

## Compatibilidade e reversão

- Não use em jogos com anti-cheat. A camada é carregada no processo do jogo.
- OpenGL, Vulkan de 32 bits, HDR e aplicativos Flatpak não são suportados. Textos e HUD podem apresentar artefatos.
- Se a imagem falhar, experimente **Modo de compatibilidade**. Se o jogo não iniciar, desconecte-o em **Escolher jogos** ou use temporariamente `DISABLE_ZEROFG_VK=1 %command%` nas opções de inicialização.
- Se usar o plugin Decky Launch Options, prefira a versão 1.19.0 ou mais recente. Em caso de conflito, verifique se a opção original contém uma entrada duplicada `.dlo/run`.
- Para reverter, desative a geração, use **Desconectar todos** e remova o plugin pelo Decky. Se desejar a versão original, instale o [ZIP oficial](https://github.com/sherkovpt/Decky-ZeroFG-VK/releases).
  Ao remover o plugin sem desconectar os jogos, o inicializador permanece na pasta pessoal para que as opções de inicialização continuem válidas.

## Implementação

O controlador em [deck_pacer.h](layer/src/deck_pacer.h) observa os últimos oito intervalos reais. Usa limites diferentes para entrar e sair da interpolação.
Perto da meta o jogo segue diretamente para o driver. Nos demais casos, o relógio de saída reserva uma ou duas posições por par.
O perfil consulta a frequência informada pelo Gamescope e usa 60 se ela for desconhecida. Não introduz atrasos aleatórios para sondar a tela.

Para iniciar a previsão, a média precisa ficar entre 32 e 35 ms, com pelo menos sete dos últimos oito intervalos entre 26,5 e 40 ms, incluindo o atual. O controlador só usa a previsão com um período de saída de até 17 ms. Essa média usa apenas os intervalos dentro da faixa. A geração não atravessa uma travada longa. Quando o jogo retoma os 30 FPS depois de uma única travada, o próximo par estável pode voltar a exibir o quadro real primeiro. A média que define a quantidade de quadros continua usando a janela completa. A faixa de permanência é um pouco mais larga para evitar trocas repetidas.

Nesse modo, a fila recebe, em ordem, a cópia do quadro real, o pedido de apresentação do real e o trabalho de previsão. Um semáforo por imagem protege a exibição do real. A busca da imagem extra e a preparação dos comandos de previsão só começam depois de apresentar o real ao driver. Se a chamada voltar após o prazo da previsão, a camada descarta a previsão antes de adquirir outra imagem. Só o quadro previsto recebe uma correção de horário para compensar o custo de envio, limitada a um quarto do período de saída. O [shader de previsão](layer/shaders/deck_predict.comp) usa o fluxo óptico dos dois últimos quadros reais, limita o avanço a 55% do deslocamento e preserva a imagem atual em cortes ou regiões de baixa confiança. O histórico contém apenas imagens do jogo.

O [caminho Vulkan](layer/src/swapchain.cpp) pede duas imagens extras na criação, mantém três imagens de histórico e limita a dois os trabalhos em voo na camada.
Os shaders começam a ser preparados em segundo plano quando o jogo precisa de interpolação. O jogo continua enviando quadros reais durante essa etapa. O driver ainda pode fazer trabalho adicional na primeira execução.
A tentativa de adquirir uma imagem para o quadro gerado usa tempo de espera zero. Se faltar imagem, a prioridade é o quadro real. Na interpolação, uma única cópia real anterior pode continuar em voo, sempre em ordem. Uma previsão nunca ultrapassa um quadro pendente.
Quando a fila Vulkan oferece contadores de tempo, a camada mede o custo do quadro gerado na GPU depois da cópia do quadro real. Antes, o tempo até a confirmação de conclusão podia incluir trabalho do próprio jogo e disparar uma pausa mesmo com a geração rápida. Sem uma medição válida, a camada continua usando o tempo total como proteção.
A 60 Hz, o orçamento normal de geração é de 16,7 ms. A partir de 40 FPS reais, um quadro interpolado isolado pode usar até 1,25 período se o custo tiver sido medido, não houver indícios de fila e a conclusão ocorrer com mais de 2 ms de folga em relação ao último intervalo real e à média recente. É preciso ter passado pelo menos dois períodos desde a geração anterior. Essa tolerância não acrescenta espera nem se aplica à previsão de 30 FPS.

A proteção pausa a geração após três violações consecutivas do orçamento ou de um limite de conclusão de dois períodos mais 4 ms. Também pausa se o tempo até o retorno da apresentação do quadro real ultrapassar esse limite três vezes seguidas, ou se faltarem recursos ou prazo para seis tentativas de preenchimento. Descartes intencionais para reduzir a fila e variações isoladas no ritmo de entrada ficam fora da contagem de indisponibilidade.
Se três gerações seguidas ultrapassarem o orçamento segundo os contadores da GPU, o ZeroFG tenta reduzir em um nível a grade de movimento. A 1280×800, ela passa de 320×200 para 160×100. Os quadros reais e a saída mantêm a resolução original. O modo de recuperação aparece como **Movimento simplificado** no painel e `reduced_flow: true` no diagnóstico. A preparação acontece em segundo plano durante a pausa. Se a alocação falhar, o motor anterior continua disponível.

A troca ocorre no máximo uma vez por instância do motor, em imagens de até 1600 pixels de largura. Uma espera pela fila ou pela apresentação, sozinha, preserva o detalhe do movimento. Se notar rastros, reduza os gráficos e reinicie o jogo para começar com a grade normal. Se o custo continuar alto mesmo com a grade reduzida, a proteção pode pausar a geração de novo.

Com a grade reduzida, o controlador também verifica a folga quando a entrada oscila abaixo de 40 FPS. Se duas interpolações seguidas custarem um pouco mais que um período e terminarem com mais de 2 ms de folga, ele pode omitir o preenchimento adjacente. O quadro real segue sem espera programada. A próxima interpolação ainda precisa terminar no orçamento ou atender à regra de preenchimento isolado. Nessa condição, duas confirmações de exibição demoradas já permitem pular um preenchimento para reduzir a fila. A previsão perto de 30 FPS continua com o limite de um período.

As novas tentativas aguardam 1, 2, 4 e até 8 segundos. Em caso de pequeno excesso medido na GPU sem travamento ou indícios de fila, o intervalo fica limitado a 2 segundos. Atingir a meta com quadros reais encerra a pausa da GPU. Uma falha na apresentação ou na fila mantém a proteção. Quando há confirmação de apresentação, três sinais de fila longa permitem descartar um preenchimento para reduzi-la.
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
```

O ZIP fica em `out/`. Para os testes de integração use o Vulkan Loader, lavapipe e as camadas de validação Khronos.

```sh
python3 -m unittest discover tests
bash scripts/build-layer.sh --test
python3 layer/tests/run.py build/test --only deck --keep build/deck-traces
python3 layer/tests/run.py build/test --only deck-varying
python3 layer/tests/run.py build/test --only deck-varying-recover
python3 layer/tests/run.py build/test --only deck-varying-cost
python3 layer/tests/run.py build/test --validation /usr/share/vulkan/explicit_layer.d
python3 layer/tests/run.py build/test
python3 tests/e2e.py build/test/test_game
python3 tests/e2e.py build/test/test_game --toggle-prediction
python3 tests/e2e.py build/test/test_game --dynamic-44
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
