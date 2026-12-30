# ZeroFG no Steam Deck a 60 Hz

Pesquisa de 30/12/2026 · [Versão analisada, .10](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/VALIDACAO.md) · Trails in the Sky 2nd Chapter a 1152×720 com upscale automático

**Prioridade para o próximo teste**. Descobrir quanto tempo o jogo espera pelo ZeroFG quando cai para 30 FPS. Manter o envio imediato do quadro real, o alvo dinâmico de 60 FPS e o FSR do Gamescope. Medir a espera antes de mudar o algoritmo de previsão.

## O que os dados atuais mostram

Reanalisei os arquivos [padrão](validacao/replay-60-v8.csv) e [sob variação adicional](validacao/stress-60-v8.csv). A [validação da .9](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.9/VALIDACAO.md) confirmou as mesmas saídas da .8 nesses dois testes. A .10 preservou a camada Vulkan da .9. Essa comparação usa os dados existentes e não inclui uma partida no Deck.

Cada linha abaixo reúne seis pares de cenários. Dentro do par, só muda se o [simulador](bench/replay.cpp) informa ao agendador quando o quadro real chegou à tela simulada. Os tempos são médias dos p95 de cada cenário, da entrada do quadro real na camada até a tela simulada. Valores menores são melhores. A última coluna soma as atualizações de 60 Hz que ficaram sem imagem nova.

| Entrada do jogo | Sem confirmação | Com confirmação | FPS enviados sem → com | Atualizações vazias sem → com |
|---|---:|---:|---:|---:|
| 30 FPS fixos, padrão | 20,11 ms | 20,11 ms | 60,00 → 60,00 | 0 → 0 |
| 30 a 59 e volta, padrão | 30,90 ms | 21,75 ms | 59,87 → 59,98 | 434 → 66 |
| 30 a 59 e volta, variação adicional | 31,95 ms | 23,96 ms | 59,83 → 59,89 | 563 → 384 |
| Mudanças bruscas de patamar, variação adicional | 32,35 ms | 29,76 ms | 59,48 → 59,13 | 1.912 → 3.141 |

Dos 120 pares, o p95 caiu em 112, empatou em seis e piorou em dois. Os dois casos de piora ocorreram com mudanças bruscas de patamar. Nessa carga, o p95 médio caiu, mas aumentaram as atualizações vazias. Avaliar só latência ou só FPS esconderia essa troca.

**Como reproduzir a tabela**. Em cada arquivo, filtre `version=deck.8` e agrupe por `input` e `feedback`. Compare as linhas de mesmo `hz`, `latch_ms` e `jitter_us`. Use a média de `p95_ms` e `sent` e a soma de `empty_60hz`. A entrada `0` percorre 30–59–30 e a `-2` alterna patamares, de 31 a 58 FPS no teste de variação adicional. Cada cenário tem 24 mil quadros reais analisados.

A [versão .10 já usa confirmações quando disponíveis](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/layer/src/swapchain.cpp#L1368-L1394). A diferença da tabela representa o efeito desse sinal no modelo e já está contemplada quando a .10 recebe confirmações úteis. A confirmação do [Vulkan](https://docs.vulkan.org/refpages/latest/refpages/source/vkWaitForPresent2KHR.html) pode ocorrer até para uma apresentação substituída. A coleta atual não mede o instante físico em que o pixel muda.

## O que vale aproveitar de outros projetos

### 1. MAKO e a queda para 30 FPS

O [agendador do MAKO](https://github.com/eugeniosegala/MAKO/blob/118f9a7bb16a38dca461dc2b61f4db6ca3549864/engine/mako-render/src/adaptive_scheduler.cpp#L1674-L1782) separa indícios de espera por fila, sincronização da GPU e tempo gasto pelo aplicativo dentro da camada. A [recuperação da taxa nativa](https://github.com/eugeniosegala/MAKO/blob/118f9a7bb16a38dca461dc2b61f4db6ca3549864/engine/docs/ADAPTIVE-VALIDATION.md#L439-L461) usa amostras curtas sem geração para testar se a fila estava segurando o jogo.

Na .10, [adquirir a próxima imagem](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/layer/src/swapchain.h#L295-L335) pode levar tempo fora da chamada de apresentação. Começaria medindo essa espera, distinguindo consulta imediata, prazo finito e espera ilimitada. Registraria separadamente a espera pelo acesso à fila, a duração da apresentação sintética no driver e o atraso em relação ao prazo. O [caminho de apresentação](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/layer/src/swapchain.cpp#L1321-L1363) já lê parte dos relógios necessários.

Só depois de confirmar espera persistente testaria omitir uma previsão e observar se o próximo real chega mais cedo. Descartar a primeira amostra que ainda reflete a fila antiga. Se os FPS reais não reagirem, retomar a geração e evitar repetir a sondagem. Em 30 FPS naturalmente estáveis, uma omissão pode causar um intervalo visível de 33,3 ms.

### 2. FSR 3 da AMD e o prazo para gerar

O [código Vulkan da AMD](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/7539ae8b6568ad29ed78a753404351daf3b5cca7/Kits/FidelityFX/framegeneration/fsr3/vk/FrameInterpolationSwapchainVK.cpp#L1080-L1126) considera dez intervalos recentes, sua dispersão e uma margem de segurança. O desenho usa interpolação e temporização de Windows. O ZeroFG pode aproveitar a estatística mantendo a ordem real primeiro.

A [.10 já verifica o prazo antes de reservar uma imagem](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/layer/src/swapchain.cpp#L793-L812). Um prazo ainda aberto pode ser insuficiente para concluir o serviço. No primeiro experimento, calcular em paralelo quantas previsões teriam sido evitadas usando o custo recente após o retorno do real e a margem até a apresentação útil. Não descartar nada nessa fase. Comparar as decisões hipotéticas com os atrasos observados. Separar tempo de GPU de espera do driver e evitar contar o mesmo intervalo duas vezes.

### 3. afmf-linux e o custo na GPU

O [afmf-linux](https://github.com/serialexperimentslainnnn/afmf-linux/blob/7a5a614ad4eb4db29bd4a33b598ab8213ff3a7fd/src/framegen_record.c#L140-L198) mede estágios separadamente. Na [busca de movimento](https://github.com/serialexperimentslainnnn/afmf-linux/blob/7a5a614ad4eb4db29bd4a33b598ab8213ff3a7fd/shaders/fidelityfx/opticalflow/ffx_opticalflow_compute_optical_flow_v5.h#L293-L354), pode encerrar cedo quando o bloco está parado ou a previsão inicial já explica bem a imagem.

Medir o custo de construir a pirâmide, buscar movimento e compor a previsão no Deck. Se a busca dominar, comparar o refinamento atual com uma saída antecipada por bloco. Preservar a busca em áreas com movimento conflitante, objetos pequenos ou viradas. Começar em diálogos e cenários quase parados do Trails. Um pixel imóvel isolado não basta para excluir a chegada de um objeto vizinho.

### 4. Ghostframe e FlowScale Improved, rastros e textos

O [Ghostframe](https://github.com/Lyamon4/ghostframe/blob/2d04c0fddf1af00a2cd9810dc62c7ccdbbb150a9/src/shaders/compose.wgsl#L61-L85) gasta mais trabalho onde os vetores vizinhos divergem. O [FlowScale Improved](https://github.com/ForetSereine/flowscale-improved/blob/8f91846797889d9541c68b1d2952d535cf8eb690/src/framegen/shaders/warp_blend.hlsl#L61-L87) compara candidatos e trata regiões que perderam correspondência. O [shader do ZeroFG](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/layer/shaders/deck_predict.comp#L47-L107) já examina vizinhos e protege detalhes fixos. Testaria limitar a análise mais cara às bordas duvidosas, medindo o custo adicional de identificá-las.

O Ghostframe também usa [cenas de referência](https://github.com/Lyamon4/ghostframe/blob/2d04c0fddf1af00a2cd9810dc62c7ccdbbb150a9/src/scene.rs#L1-L20) e [comparação com render conhecido](https://github.com/Lyamon4/ghostframe/blob/2d04c0fddf1af00a2cd9810dc62c7ccdbbb150a9/src/main.rs#L116-L143). Para a previsão do ZeroFG, fornecer só dois quadros passados e guardar o render futuro exclusivamente para avaliação. A 30 FPS fixos, comparar com a imagem que deveria aparecer 16,67 ms depois do segundo quadro. Avaliar separadamente texto fino, cabelo, contorno do personagem, fundo recém-revelado e corte de câmera. Preservar os [testes atuais de reversão e HUD](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/layer/tests/run.py#L222-L263).

## Como decidir se a mudança vale a pena

1. Medir primeiro sem mudar a cadência. Incluir a cobertura das confirmações, a parcela com fase estável e tempos de aquisição e retorno por faixa de FPS. A [.10](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/py_modules/zerofg_vk/metrics.py#L19-L31) já separa as amostras de 28 a menos de 33 FPS. Marcar ausência de informação como desconhecida.
2. Repetir os perfis padrão e de estresse e incluir custos de GPU de 8, 12, 16 e 20 ms, bloqueios do driver e perda temporária de confirmações. O [modelo atual](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.10/bench/replay.cpp#L71-L84) limita a geração simulada a 9 ms e usa envio do real em 0,3 ms.
3. No Deck, comparar quatro passagens na ordem A/B/B/A com a mesma cena, 60 Hz, 1152×720, FSR confirmado e os mesmos limites de energia e fila. Separar 30 FPS sustentados, quedas rápidas e recuperação para 55–59 FPS.
4. Aceitar mudanças só se a espera cair de forma repetível, sem perda relevante de FPS reais, aumento de intervalos longos ou piora visível em textos e contornos. Uma média de 60 envios por segundo não basta. Para validar a meta de 80 ms, medir o botão e a tela juntos em alta velocidade.

## Fontes e escopo

Foram estudadas ideias e resultados de terceiros, sem incorporar código externo. Consulte as licenças nas revisões analisadas de [MAKO, GPL-3.0 ou posterior](https://github.com/eugeniosegala/MAKO/blob/118f9a7bb16a38dca461dc2b61f4db6ca3549864/LICENSE.md#L1-L7), [afmf-linux, GPL-3.0-only](https://github.com/serialexperimentslainnnn/afmf-linux/blob/7a5a614ad4eb4db29bd4a33b598ab8213ff3a7fd/README.md#L1-L8), [Ghostframe, MIT](https://github.com/Lyamon4/ghostframe/blob/2d04c0fddf1af00a2cd9810dc62c7ccdbbb150a9/LICENSE), [FlowScale Improved, MIT](https://github.com/ForetSereine/flowscale-improved/blob/8f91846797889d9541c68b1d2952d535cf8eb690/LICENSE) e [arquivo do FSR 3, MIT](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/7539ae8b6568ad29ed78a753404351daf3b5cca7/Kits/FidelityFX/framegeneration/fsr3/vk/FrameInterpolationSwapchainVK.cpp#L1-L24).
