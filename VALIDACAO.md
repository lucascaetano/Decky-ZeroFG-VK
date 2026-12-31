# ZeroFG .14 · Steam Deck a 60 Hz

**O que foi verificado.** Os jogos e o monitor dos testes são sintéticos. `real_fps` conta os quadros do jogo. `shown_fps` conta os envios ao driver, que podem incluir previsões. O compositor pode descartar um envio. O teste não mede fótons, o botão físico nem o tempo de resposta da tela. As taxas observadas no Trails motivaram os testes, mas não há um traço dos tempos de quadro dessa partida.

## Limite do jogo e saída dinâmica

O valor `deck_real_cap` só pode ser salvo em perfil individual. Vale 0 (Livre), 30 ou 40. O campo `fps_cap` da configuração manual permanece independente. O teto da .14 controla o retorno à próxima iteração do jogo, depois do encaminhamento do quadro real. O dispositivo continua com alvo de 60 Hz e a tarefa da previsão pode enviar seu quadro durante a espera. O intervalo até o próximo prazo é recalculado quando se troca o teto. Um jogo mais lento não precisa aguardar o prazo vencido.

[Ensaio com a biblioteca de produção](validacao/limite-60-v14.csv) em Linux. No mesmo processo, a fonte de 90 FPS passou por Livre, teto de 40, menu, retomada, teto de 30 e Livre. Houve outro teste com uma fonte de 30 FPS. A tabela mostra medianas de janelas de aproximadamente um segundo marcadas como estáveis, depois de dois segundos em cada etapa. O arquivo inclui o aquecimento, as transições e as leituras sem arredondar para FPS inteiros.

| Etapa | Reais por segundo | Envios por segundo |
|---|---:|---:|
| Livre | 60 | 60 |
| 40 FPS | 40 | 60 |
| Menu Steam com teto de 40 | 40 | 40 |
| Retomada com teto de 40 | 40 | 60 |
| 30 FPS | 30 | 60 |
| Volta a Livre | 60 | 60 |
| Fonte de 30 com teto de 40 | 30 | 60 |

Na primeira janela que misturou jogo e menu, o contador ainda marcou 40 → 57,6. As três seguintes marcaram 40 → 40. As quatro conservaram 40 → 60 como a leitura anterior. Ao retirar o teto de 30, uma janela chegou a 63,2 → 65,2 antes de estabilizar em 60 → 60. A tela de 60 Hz não exibe todas essas submissões.

Durante a pausa no menu, o painel mostra a última leitura completa da partida se ela tiver até 1,5 s na entrada do menu. O aviso de proximidade do alvo só aparece com taxa real arredondada de pelo menos 59 para a meta de 60. O contador `layer_p95_ms` inclui a espera intencional do limitador. O contador `submit_p95_ms` mede até o envio do real. Nenhum deles determina o atraso do botão à tela.

## Intervalos curtos e longos

Uma mesma média de 40 FPS pode vir de intervalos de 25 ms, de um e dois ciclos de 60 Hz ou de pares como 13 e 37 ms. Na .13, 13 ms era um intervalo curto demais para prever o movimento e 37 ms podia ser considerado uma travada. O jogo podia ficar sem extras. Em 45 FPS com um intervalo duplo a cada três, o critério de início também podia deixar a geração inativa.

A .14 procura uma sequência repetida de um e dois ciclos. Confere o desvio acumulado em oito intervalos e só usa a repetição se ela contém os dois comprimentos. Para o caso fora dessa grade, exige 40 transições alternadas consecutivas, quatro pares recentes consistentes, retorno do driver em até 4,5 ms e folga na fila. A previsão parte do intervalo curto e continua limitada a metade dele. Oscilações isoladas não ativam essa exceção.

[Ensaio Vulkan com depuração](validacao/linux-60-v14.csv) em Linux, Xvfb e lavapipe com relógio simulado em 2× e validação de sincronização. As colunas `trace_*` agregam cinco segundos a partir de 2,004 s, ou três segundos no controle de 44 FPS. As colunas de estado e cadência usam a última janela de aproximadamente um segundo. A linha `trails-switch` usa taxas de entrada de 38, 40, 38, 44, 40 e 38 FPS com variação de tempo entre quadros. É uma simulação.

| Cenário de entrada | Envios/s .13 | Envios/s .14 | Intervalos acima de 25 ms .13 → .14 |
|---|---:|---:|---:|
| 40 FPS com 13 e 37 ms alternados | 40,0 | 60,0 | 100 → 100 |
| 38 FPS em ciclos inteiros | 59,0 | 59,8 | 82 → 41 |
| 40 FPS em ciclos inteiros | 58,8 | 59,8 | 99 → 32 |
| 45 FPS em ciclos inteiros | 45,0 | 59,8 | 75 → 31 |
| 44 FPS regulares | 60,0 | 59,67 | 0 → 0 |
| Variação de 38 a 44 FPS | 59,8 | 60,0 | 68 → 72 |
| Teto de 30 FPS | Indisponível | 60,0 | 0 na .14 |
| Teto de 40 FPS | Indisponível | 59,8 | 33 na .14 |

Os oito casos da .14 passaram, com 2.776 reais e 1.360 pares de previsão sem erros de ordem ou validação. A rodada de depuração usou a compilação anterior ao ajuste final que mantém o teto na pausa do menu. Os oito casos rodam sem abrir o menu. O teste de produção acima usa a correção final.

Em 13/37 ms, os intervalos maiores que 33 ms passaram de 100 para zero. Os maiores que 25 ms continuaram em 100 porque a previsão sai cedo para limitar a extrapolação de movimento. Outra execução da correção sem teto registrou 59,4 envios/s. A média próxima de 60 não significa intervalos uniformes de 16,67 ms. O caso variável teve quatro intervalos longos a mais. Diferenças pequenas em janelas curtas podem refletir variação do teste.

## Simulação reproduzível do agendador

[Resultados completos](validacao/cadencia-60-v14.csv) com [o mesmo programa](bench/cadence.cpp) compilado contra os dois cabeçalhos. São 588 condições por versão, 200 entradas para aquecer e 2.400 medidas por condição. O gerador pseudoaleatório usa semente fixa. O modelo representa uma fila ordenada com corte de 3,5 ms, custo de GPU de 5 ou 12 ms, com ou sem confirmação do real. O atraso artificial em cada chegada varia de zero ao valor em `jitter_us`. O teste injeta os tempos de entrada diretamente, sem o limitador.

- Em 108 casos de 38 a 46 FPS alinhados a ciclos inteiros (`ticks`), a média passou de 57,74 para 60,00 envios/s. Com intervalos regulares (`even`), permaneceu em 59,98.
- A 38 FPS, alternando intervalos a partir de 13,5 ms (`boundary`) com até 1,1 ms de variação, o resultado passou de 42,20 para 57 envios/s. Há um intervalo longo a cada dois reais. Usá-lo só uma vez dá 19 extras por segundo. Forçar mais extras nesse padrão pode atrasar o próximo real.
- No padrão `mixed`, o ritmo muda a cada 85 reais. A média caiu ligeiramente de 59,04 para 58,89 e a média dos p95 simulados da chegada do real até o ciclo de exibição passou de 33,22 para 32,84 ms. A coluna `extra_before_short` só é avaliada em `ticks`, `mixed` e `drift`. O modelo não prevê o desempenho da GPU do Steam Deck.

A partir da raiz da .14, com o histórico da .13 disponível e um compilador C++20, os comandos abaixo criam uma pasta temporária para o ensaio.

```sh
tmp=$(mktemp -d)
mkdir "$tmp/prev"
git show v0.6.0-deck.13:layer/src/deck_pacer.h > "$tmp/prev/deck_pacer.h"
c++ -O2 -std=c++20 -I"$tmp/prev" bench/cadence.cpp -o "$tmp/v13"
c++ -O2 -std=c++20 -Ilayer/src bench/cadence.cpp -o "$tmp/v14"
"$tmp/v13"
"$tmp/v14"
```

Os CSVs de cada execução têm as mesmas colunas após retirar a coluna inicial de versão. Para repetir os casos Vulkan, siga a [compilação do projeto](README.md) e execute individualmente os cenários com `--only`.

```sh
for caso in deck-cap-30 deck-cap-40 deck-alternate-40 deck-ticks-38 deck-ticks-40 deck-ticks-45 deck-44-lcd
do
  xvfb-run -a python3 layer/tests/run.py build/test --x11 --time-scale 2 --only "$caso" --validation /usr/share/vulkan/explicit_layer.d
done
```

O validador verifica ordem, sincronização e integridade. Para cobrar também os limites de desempenho do roteiro, repita sem `--validation`.

## Verificações e limites

- Passaram as unidades C++, 87 testes Python do projeto, 10 da camada, a verificação TypeScript e 24 testes Node. Os 48 casos de pressão e os 15 de recuperação conservaram as saídas da [versão .13](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.13/VALIDACAO.md).
- A instalação simulada em Linux verificou atualização, reversão e persistência de perfis. A interface foi conferida em prévia local estreita. O teste do atualizador usa o código da .13 e simula a confirmação do Decky. O protocolo do receptor não mudou.
- No aparelho, compare **Livre**, **40 FPS** e **30 FPS** no mesmo percurso do Trails em 1152×720, a 60 Hz, sem o limitador do Steam, com o mesmo TDP, perfil de fila e upscale. Aqueça 30 segundos e meça dois minutos por etapa com o menu fechado. Confira os dois números em **Mostrar FPS no jogo → Detalhes**. Repita na ordem inversa.
- Para conferir a meta de menos de 80 ms, filme botão e tela juntos a 240 quadros/s ou mais e compare mediana e p95 de pelo menos 50 ações por condição. Os extras não recebem uma nova leitura dos controles. A 30 FPS reais, o intervalo de simulação é de cerca de 33,3 ms, contra 25 ms a 40 FPS.

---

# Histórico da .13 no Steam Deck a 60 Hz

**Versão experimental para teste.** O [plano da .13](PLANO-0.6.0-deck.13.md) definiu metas para jogos compatíveis. A geração usa no máximo um extra por real. Com 26 reais o teto é 52 envios/s. A 30 reais o jogo ainda produz um quadro a cada 33,33 ms. Os extras não leem o controle de novo. Sem filmar o botão e a tela no aparelho, não é possível afirmar que a latência fica abaixo de 80 ms.

## O que mudou em relação à [.12](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.12/VALIDACAO.md)

- **Ritmo.** Em uma queda rápida, o agendador conserva a fase confirmada se os oito intervalos ainda forem válidos. Na primeira mudança evita alinhar o extra pelo ritmo antigo e limita a expansão da previsão. O segundo intervalo confirma a mudança. Mantém o estimador de tendência nas rampas e o caminho conservador sem confirmação. Continua descartando previsões vencidas antes de reservar a imagem.
- **Recuperação.** Duas amostras em três entre 16 e menos de 19,5 ms de GPU permitem preparar uma grade menor em segundo plano. A troca exige compatibilidade, previsão disponível e término do trabalho anterior. Após três excessos leves com folga para o próximo real, a primeira tentativa de retomar exige dois a quatro reais a um ritmo seguro. A tentativa tem intervalo mínimo de três segundos. Se falhar logo, cumpre o saldo da pausa original. Falhas de fila, driver e GPU severa mantêm os recuos de segurança.
- **Busca de movimento.** O motor usa timestamps concluídos para reconhecer pressão e compara o custo recente depois do real com o prazo disponível. Não soma o tempo de GPU duas vezes. Em pares estáveis sob pressão, pode pedir dois passos perto de 33–39 reais. O motor verifica a continuidade. Em pares espaçados usa no mínimo três passos com o movimento grosseiro do próprio par, somente com histórico suficiente. O primeiro par e os caminhos sem os requisitos mantêm a busca completa. A .13 distingue pedido e limite realmente gravado nos comandos. Esse limite não comprova quantas iterações cada bloco executou no shader.
- **Upscale.** O FSR automático tolera um incidente curto de fila ou imagem se já estiver sob controle do plugin. Continua cedendo à escolha manual. O aprendizado vale para a sessão da cadeia de imagens. Não há gravação de perfis aprendidos nem troca automática de TDP ou resolução em jogo.
- **Medição.** Um histograma fixo de 250 µs acompanha os intervalos entre envios úteis. Acima de 128 ms, o último grupo usa o máximo da janela. Pausas superiores a um segundo reiniciam essa medição, e o histórico de movimento continua expirando antes. As janelas com menu são excluídas. A [documentação do receptor](receiver/LEIA-ME.md) explica os limites da amostragem e do formato 4. As confirmações dos reais não medem a taxa de exibição dos extras.

## Agendador a 60 Hz

Comparação determinística, sem renderização. Cada linha combina seis configurações e 16 fases de tela por configuração. Cada fase usa 1.800 reais, com 300 de aquecimento. Percentual calculado pela soma dos segundos completos com 59 a 61 envios, dividida pela soma dos segundos completos. Vazios são intervalos simulados de 60 Hz sem um envio novo. Não há cópias por erro nesse modelo.

| Cenário | Janelas .12 | Janelas .13 | Vazios .12 | Vazios .13 |
|---|---:|---:|---:|---:|
| 30 fixos, carga normal, com confirmações | 100% | 100% | 0 | 0 |
| 30 fixos, estresse, com confirmações | 99,91% | 99,91% | 24 | 24 |
| Patamares, carga normal, com confirmações | 96,76% | 99,05% | 543 | 357 |
| Patamares, estresse, com confirmações | 74,04% | 95,66% | 3.141 | 1.001 |
| Rampa, estresse, com confirmações | 98,07% | 98,10% | 384 | 384 |
| Patamares, estresse, sem confirmações | 81,76% | 81,76% | 1.912 | 1.912 |
| Patamares inéditos, confirmações intermitentes | 88,55% | 91,21% | 1.795 | 1.504 |
| Rampa inédita, confirmações intermitentes | 92,62% | 92,62% | 1.225 | 1.227 |

No estresse por patamares com confirmação, a média das seis taxas de lacunas acima de 25 ms caiu de 224,43 para 193,21 por minuto, queda de **13,9%**, aquém dos 25% propostos. Acima de 33,3 ms, passou de 12,25 para 5,79 por minuto. A camada e o teste de recuperação usam o corte de 33,333333 ms. A meta de 95% ainda falha nos patamares sem confirmação e em sequências inéditas com confirmações intermitentes. Não houve retenção deliberada de reais nos replays. Isso não exclui atrasos do driver.

A média dos p95 entre entrada do real na camada e exibição simulada caiu de 29,761 para 25,242 ms nesse estresse. Em carga normal por patamares com confirmação subiu de 22,624 para 23,308 ms. A maior piora individual foi de 2,168 ms em estresse. Esse indicador começa depois da simulação do jogo. O deslocamento opcional do extra em até 1 ms ficou desligado porque, no mesmo estresse, manteve 1.001 vazios e aumentou o desvio quadrático médio dos intervalos de 4,287 para 4,338 ms.

Consulte [janelas completas](validacao/windows-60-v13.csv), [cenários regulares](validacao/replay-60-v13.csv), [estresse](validacao/stress-60-v13.csv) e [variantes isoladas de fase](validacao/phase-60-v13.csv). Em `windows`, use `input=-2` para patamares, `0` para rampa e `-1` para oscilação. `holdout=1` altera os patamares, a variação temporal e os cortes do compositor. Com `feedback=1`, interrompe as confirmações em 49 de cada 170 reais.

## Pressão, falhas e recuperação

[Quinze pares de cenários simulados](validacao/recovery-60-v13.csv) com dois segundos de aquecimento e oito medidos, sem confirmação do compositor. Os custos de cada grade e o tempo de construção são hipóteses explícitas. Nenhum ganho é atribuído à busca curta. Após a volta da carga normal, o teste mede o primeiro extra e três janelas consecutivas de 250 ms com ao menos 14 envios úteis por janela. Na camada em execução o relógio de recuperação começa ao sair da pausa porque o custo da cena durante a pausa é desconhecido.

| Cenário | Envios úteis .12 → .13 | Pausa em ms | Recuperação em ms |
|---|---:|---:|---:|
| 8 → 18 → 8 ms, quatro reais de pico, construção de 20 ms | 449 → 478 | 1.000 → 33 | 1.750 → 750 |
| Mesmo pico, construção de 120 ms | 449 → 477 | 1.000 → 33 | 1.750 → 1.000 |
| Um segundo de pico, sem ganho na grade menor | 449 → 452 | 1.000 → 833 | 1.000 → 1.000 |
| 20 ms contínuos, sem ganho | 255 → 255 | 7.366 → 7.366 | Sem alívio da carga |
| Bloqueio no driver | 444 → 444 | 966 → 966 | 1.000 → 1.000 |
| 59 → 30 → 26 → 30 → 59 | 458 → 458 | 0 → 0 | 750 → 750 |

No primeiro caso o primeiro extra passou de 1.016 para 50 ms após a normalização e as lacunas acima de 25 ms de 31 para 2. Em nenhum dos 15 cenários houve menos envios úteis, mais lacunas ou mais tempo em pausa. Falta de memória e recusa da grade menor foram simuladas separadamente. `-1` nos campos de retorno indica que não houve recuperação observável até o fim. A simulação não reproduz o custo real de duas grades na GPU do Deck.

Para repetir, compile `bench/replay.cpp` e `bench/pressure.cpp` com C++20 e `-Ilayer/src`, uma vez com `-DZFGL_DECK12_PACING` e outra sem a definição. Use `--windows`, `--stress` ou nenhum argumento no replay, e `--recovery` no teste de pressão. A compilação de controle reproduziu as 600 linhas de agendamento da .12 e os 48 casos originais de pressão. Para reverter o plugin no aparelho, use o [ZIP da .12](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.12/Decky-ZeroFG-VK-v0.6.0-deck.12.zip) com o jogo fechado.

## Linux e Vulkan

As bibliotecas e a cena da .12 foram recompiladas com os mesmos hashes da publicação de controle. Para a .13, a cena de produção mantém o hash anterior. Os três pacotes foram gerados duas vezes com resultados idênticos. Os dois ZIPs destinados ao Deck carregam a mesma biblioteca x86-64 de produção, SHA-256 `df43bcd37ea1578e0063ba0b2fd055287740a6cf96a124df7bdbad02e72b5710`. A versão de depuração inclui recursos de teste que o empacotador rejeita.

[Quatro passagens pelo teste portátil](validacao/portatil-60-v13.csv) em Debian 13 virtualizado, Xvfb e lavapipe por software. Cada passagem usou `python3 medir.py --variar --size 480x270 --segundos 36`. As duas primeiras amostras de cada passagem estão no arquivo e foram excluídas do cálculo. A comparação entre versões usa a taxa original de envios ao driver. A .13 também permite excluir cópias por erro e conferir os intervalos.

| Ordem | Versão | Média de reais/s | Janelas de 59 a 61 envios/s | Mínimo de envios/s | Mediana do p95 para enviar o real | Mediana do p95 da camada |
|---:|---|---:|---:|---:|---:|---:|
| 1 | .12 | 42,055 | 32/33 | 58,5 | 0,15 ms | 0,45 ms |
| 2 | .13 | 42,052 | 33/33 | 59,0 | 0,15 ms | 0,41 ms |
| 3 | .13 | 42,045 | 32/33 | 58,6 | 0,15 ms | 0,43 ms |
| 4 | .12 | 42,042 | 32/33 | 58,7 | 0,14 ms | 0,39 ms |

A mediana de envios foi 60 nas quatro passagens. A diferença de uma janela entre versões é pequena demais para atribuir ganho à mudança. As 66 janelas válidas da .13 também passaram pelo leitor do formato 4. Foram 3.997 envios úteis em 66,704 s, média de **59,92/s**, com 65/66 janelas na faixa, 241 lacunas acima de 25 ms e nenhuma acima de 33,33 ms. Houve 1.198 decisões de extra, com 1.193 envios, três descartes por histórico, dois intencionais e zero repetições. Dos 1.193, o motor gravou 438 limites de dois passos, 498 de três e 257 de quatro. O FSR real do Gamescope e a APU do Deck ficam fora deste ensaio.

### Movimento e contornos

[Comparação com referência analítica](validacao/quality-60-v13.csv) a 640×360 com `bench/reference.py`, cena instrumentada apenas para o teste, relógio de teste em 8× e pares de entrada iguais nas duas versões. Em 21 pares o traço fixo teve erro zero. No corte de referência o erro foi zero. Nos 20 pares móveis o pior erro absoluto médio por par aumentou de 2,5701 para 2,6098 no contorno, de 6,2348 para 6,3523 no fundo revelado e de 1,0556 para 1,0750 nos fios. Contorno e fundo ficaram dentro da tolerância de 5%. A verificação de inversão passou nas duas versões. A cena é pequena e não representa todas as câmeras, partículas e interfaces dos jogos.

### Entrada fixa a 30 FPS

Na [passagem isolada da .13](validacao/fixo-30-v13.csv), com `--fps 30 --size 480x270 --segundos 55`, as 51 janelas após as duas iniciais ficaram entre 59 e 61 envios úteis/s. Foram 1.557 reais e 1.557 previsões em 51,889 s somados pelas janelas, cerca de 60,01 envios/s com arredondamento. Nenhum intervalo acima de 25 ms. O maior mediu 17,433 ms. A meta de 98% foi atendida nesta cena com margem. Não houve teste equivalente no Trails ou em 1152×720 com FSR no aparelho.

### Camada de depuração

Nos [nove cenários Linux](validacao/linux-60-v13.csv), 3.122 reais em ordem e 1.828 pares de previsão, sem envio da previsão antes do real, divergência no prazo calculado ou erro de validação. O relógio simulado foi ajustado para 2×. As colunas de cadência descrevem a última janela de cada cenário. Os intervalos do traço excluem os primeiros 90. A execução com variação terminou em 40,9 → 59,9 na última janela, com cobertura completa no monitor simulado. As unidades C++ também passaram. Com sincronização e Khronos Validation 1.4.372 em lavapipe, passaram os casos de pico a 30 FPS com identificadores de apresentação, recuperação a 44 FPS, aquisição, HUD e superfície de 10 bits. A versão 1.4.309 do validador havia parado na espera final por um identificador de apresentação depois de 210 reais. A repetição com o validador atualizado concluiu os 210 reais sem esse bloqueio. Não foi determinada a causa da diferença entre validadores.

## Atualização, reversão e o que falta testar

O painel passou na verificação TypeScript e nos 21 testes Node. A instalação com o backend do Decky simulado em Linux como usuário comum preservou dois perfis, as opções de DXVK e VKD3D e o upscale ao atualizar, voltar à .12 e reinstalar a .13. A coleta continuou desligada. O teste de rede local verificou a negociação entre as quatro versões do protocolo e a confirmação de recebimento. No teste de menu com o sinal de foco simulado, a camada passou de 60 envios para 30 reais sem previsões e voltou à geração depois de expirar o sinal. O teste do atualizador valida o pedido de confirmação. A instalação real pelo Decky precisa ser confirmada no aparelho.

No Deck a 60 Hz, comece pelo mesmo percurso no Trails em 1152×720 com FSR confirmado. Compare nativo e duas passagens por versão na ordem .12, .13, .13, .12. Mantenha a potência e a fila iguais, aqueça 30 s e meça 120 s por passagem. Repita em 1280×800. Só experimente 1024×640 se o jogo aceitar e você quiser testar a redução com reinício. Separe os trechos abaixo de 30, as mudanças de área, as travadas e o retorno do menu.

Ainda faltam testes em aparelho com três caminhos gráficos, DXVK, VKD3D-Proton e Vulkan nativo, além de energia, temperatura e pior minuto de uma partida de 15 minutos. Para o limite de 80 ms, filme botão e tela juntos a 240 quadros/s ou mais e compare a mediana e o p95 de pelo menos 50 ações por condição. As medições internas não incluem a leitura do botão, toda a simulação do jogo e a resposta do painel.
