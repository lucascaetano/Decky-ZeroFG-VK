# Testes do ZeroFG para Steam Deck · v0.6.0-deck.4

Esta versão amplia o **Real primeiro** para a faixa de 30 a 59 FPS. A meta é 60 FPS de saída. Os testes abaixo usam uma cena sintética com uma Radeon de desktop, uma máquina virtual Linux e simulações do agendador. Os testes de DirectX 11 e 12 usam cenas próprias com DXVK e VKD3D-Proton. Ainda falta medir a resposta no *Trails in the Sky 2nd Chapter* e na tela de um Steam Deck físico.

**O que dá para concluir sobre os 80 ms**

O plugin consegue encaminhar um quadro real sem esperar a previsão. O atraso do botão até a primeira mudança de luz inclui também a leitura do controle, a simulação do jogo, o trabalho da GPU, a fila de exibição, o Gamescope e o painel. Só uma medição física confirma se a resposta chegou a tempo. O [procedimento com câmera](README.md#leitura-das-m%C3%A9tricas) explica como verificar isso.

**Resumo para quem vai jogar**

- Na Radeon de desktop, com a entrada oscilando entre 30 e 59 FPS a cada quadro, a saída da .4 ficou em 59,49 FPS com o ajuste de 60 Hz. O p95 até o envio do quadro real caiu de 25,16 para 0,057 ms na comparação com a .3. Os intervalos entre envios ficaram menos uniformes.
- A 30 FPS, a .3 já priorizava o quadro real. Perto de 59 FPS, insistir em enviar mais um quadro por segundo pode aumentar a espera na fila. Nos percursos de mudança de cena no Windows, uma interrupção de 149 segundos entre chegadas de quadros ficou sem causa confirmada. As três repetições não reproduziram a interrupção longa.
- Para testar no aparelho, veja [como instalar](README.md#como-instalar-no-steam-deck) e [como repetir os testes](#como-repetir).

## O que mudou

- O relógio de saída escolhe os intervalos que precisam de uma previsão. A 44 FPS são cerca de 16 previsões por segundo. O quadro real segue direto mesmo nos outros 28 intervalos.
- A estimativa de movimento usa até metade do último intervalo entre quadros reais, com teto de um período de saída. O controlador pode descartar uma previsão para evitar fila, respeita trabalhos anteriores e não tenta recuperar depois uma previsão perdida.
- Um histórico mais longo ajuda a diferenciar 59 FPS de 60. Sem suporte ao cálculo de previsão, o perfil conserva o modo nativo perto de 60 e a interpolação nas taxas menores. As preferências anteriores usam a mesma chave `predict_30`.
- O diagnóstico conta quadros reais enviados diretamente e previsões aceitas. Os envios diretos entram como zero na estatística de espera após a cópia. Antes o percentil dessa espera usava só os quadros que esperavam.

## Testes do agendador

Os [testes em C++](layer/tests/units.cpp) cobrem 29,97 FPS e cada inteiro de 30 a 59 com 59,94, 60 e 90 Hz, além de frequência desconhecida. Verificam cada encaminhamento real, o instante da previsão, a contagem de extras e o retorno ao modo nativo. Há casos com rajadas, intervalos alternados, picos de custo, indisponibilidade de imagem, atraso na confirmação e troca da opção durante a execução.

Em duas simulações de 12.000 quadros de entrada cada, a taxa variou continuamente entre 30 e 60 FPS, com oscilação adicional e geração de 2 a 7 ms. O teste de lógica registrou **59,965 FPS** a 60 Hz e **59,967 FPS** a 90 Hz. As duas simulações terminaram sem pausa. São resultados de um relógio simulado com folga no orçamento de GPU.

## Radeon RX 7800 XT em 1280×800

A cena Vulkan de teste e a lógica C++ da camada rodaram em uma adaptação para Windows com o driver AMD 26.12.1. Para o teste usamos janela oculta, temporizador e carregador nativos do Windows, registro de chamadas, sem salvar imagens durante a medição. Comparamos a [versão anterior](https://github.com/lucascaetano/Decky-ZeroFG-VK/tree/v0.6.0-deck.3) e a .4. Acrescentamos o mesmo registro de quadros nativos ao teste da .3. Os executáveis de Windows não integram o ZIP.

A coluna de envio p95 mede o tempo que o quadro real leva desde a entrada em `vkQueuePresentKHR` até a chamada ao driver. A coluna de retorno nos CSVs inclui o bloqueio do próprio driver. Um envio direto pode ocorrer enquanto a GPU ainda trabalha. Os tempos medidos terminam antes do painel.

### Versões .3 e .4

Cada linha resume as medianas por versão nas rodadas pareadas. Usamos 10 segundos nominais por rodada e os últimos cinco segundos de entrada. A ordem das versões se inverte de uma rodada para outra. A frequência informada ao agendador é um parâmetro, sem alterar o monitor do computador.

| Ajuste | FPS reais solicitados | Pares | Envio p95 .3 | Envio p95 .4 | Retorno p95 .4 | FPS enviados .4 | FIFO p95 .3¹ | FIFO p95 .4¹ |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 60 Hz | 30 | 4 | 0,085 | 0,084 | 0,217 | 60,00 | 20,91 | 20,87 |
| 60 Hz | 35 | 4 | 25,609 | 0,083 | 0,219 | 60,00 | 46,84 | 31,23 |
| 60 Hz | 40 | 4 | 18,366 | 0,079 | 0,214 | 60,00 | 39,10 | 28,73 |
| 60 Hz | 44 | 4 | 21,580 | 0,079 | 0,208 | 60,07 | 40,21 | 31,85 |
| 60 Hz | 45 | 4 | 18,159 | 0,076 | 0,204 | 60,06 | 38,19 | 30,46 |
| 60 Hz | 50 | 4 | 18,069 | 0,074 | 0,194 | 60,00 | 37,17 | 30,77 |
| 60 Hz | 55 | 4 | 17,201 | 0,073 | 0,197 | 60,01 | 35,49 | 31,39 |
| 60 Hz | 59 | 4 | 0,003 | 0,091 | 0,221 | 60,00 | 19,26 | 31,18 |
| 90 Hz | 30 | 2 | 0,084 | 0,085 | 0,220 | 59,99 | 13,81 | 13,80 |
| 90 Hz | 44 | 2 | 21,677 | 0,076 | 0,217 | 60,04 | 32,22 | 13,87 |
| 90 Hz | 55 | 2 | 17,275 | 0,074 | 0,218 | 60,02 | 27,87 | 14,20 |
| 90 Hz | 59 | 2 | 0,003 | 0,098 | 0,231 | 60,00 | 13,85 | 13,92 |

¹ Os tempos estão em ms. As colunas FIFO são projeções de uma fila idealizada, calculadas a partir das entregas ao driver. A metodologia está abaixo.

Em 40 pares, as 40 execuções da .4 encaminharam diretamente **9.059 de 9.059 quadros reais** das janelas de medição. O driver recebeu de 59,913 a 60,095 FPS por execução. A 44 FPS e com o ajuste de 60 Hz, o envio p95 caiu de 21,580 para 0,079 ms, cerca de 21,5 ms a menos até chamar o driver. Nesse mesmo ponto, o modelo FIFO projetou uma redução de 8,36 ms até a atualização elegível. Uma parte da espera pode passar para o driver ou para o compositor.

Os [dados das duas versões](validacao/radeon-v4-1280x800.csv) incluem as 80 execuções iniciais e 12 repetições. Repetimos os seis pares de 55 FPS após uma rejeição da apresentação por `VK_ERROR_OUT_OF_DATE_KHR` em cada execução da .3 nessa taxa. A rejeição se repetiu nas seis tentativas extras da .3, sempre fora da janela final. A .4 não teve rejeições nessas rodadas. Em uma das repetições da .3, a camada sinalizou atraso de exibição e a taxa caiu para 39,2 FPS reais e 39,7 enviados.

Uma rodada válida exige o modo esperado, entrada a até 1,5 FPS da taxa solicitada, saída a até 2 FPS da meta do modo e nenhuma rejeição na janela final. A .3 trabalha em nativo a 59 FPS. Usamos o primeiro par válido de cada combinação, indicado por `used=1`. Os 40 pares iniciais passaram pelo critério de janela. As repetições aparecem no arquivo com `repeat=1` e ficaram fora das medianas.

**A 30 FPS** a versão anterior já tinha o envio direto. A diferença de 0,001 ms é pequena demais para atribuir uma melhora à atualização. **A 59 FPS** a .3 ficava nativa e a .4 completou o envio para 60 FPS. No ajuste de 60 Hz, o modelo estimou um acréscimo de 11,92 ms na fila no p95. No ajuste de 90 Hz a diferença projetada foi de 0,07 ms. O impacto no aparelho depende do compositor, da fase da tela e do jogo.

### Quanto tempo sobra até 80 ms

No modelo de fila a 60 Hz, a .4 com 30 FPS de entrada chegou a uma atualização elegível em 20,87 ms no p95 das rodadas pareadas. Se um quadro seguisse esse cenário, o resto do percurso teria de caber em **59,13 ms** para alcançar 80 ms. A 44 FPS de entrada, os 31,85 ms projetados deixariam 48,15 ms. Essa conta é um orçamento condicional. O modelo pressupõe uma cópia rápida e pode subestimar o tempo de uma GPU ocupada. Não mede o controle, o jogo, a varredura até o pixel de interesse nem a resposta física do painel. O p95 do percurso inteiro exige observar os mesmos acionamentos do início ao fim.

### Comparação com Real primeiro desligado e verificação de toda a faixa

Na própria .4, fizemos comparações com **Real primeiro** desligado e ligado, sempre com o ajuste de 60 Hz. Cada grupo teve quatro rodadas na ordem desligado, ligado, ligado, desligado. Repetimos o grupo a 30 FPS. A tabela usa a mediana dos p95 por ajuste, em ms.

| FPS reais | Rodadas por ajuste | Envio desligado | Envio ligado | Retorno desligado | Retorno ligado | FIFO projetado desligado | FIFO projetado ligado |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 30 | 4 | 18,351 | 0,056 | 18,447 | 0,151 | 39,83 | 20,39 |
| 44 | 2 | 21,777 | 0,052 | 21,917 | 0,131 | 39,89 | 31,68 |

**A opção fez diferença a 30 FPS** quando comparada à interpolação convencional. A diferença entre as duas versões foi mínima nessa taxa porque a .3 já tinha o caminho direto.

Em seguida, testamos cada inteiro de 30 a 60 FPS uma vez, com Real primeiro ligado. Os 31 casos passaram na verificação de ordem, modo e taxa, sem rejeição do driver. Entre 30 e 59 FPS, os **6.688 quadros reais** das janelas medidas foram enviados diretamente. Houve 2.330 previsões. A saída foi de 59,900 a 60,169 FPS. Os p95 de envio ficaram entre 0,046 e 0,061 ms. Em toda a extensão das rodadas, incluindo o aquecimento, houve duas previsões canceladas antes de apresentar. A 60 FPS o modo ficou nativo, com zero previsões. Os [43 resultados](validacao/faixa-v4-1280x800.csv) incluem a comparação e a verificação da faixa.

### Comparação com a taxa mudando a cada quadro

Em cada execução a cena recebeu uma taxa por quadro, subindo de 30 até 59 e voltando até 30 em passos de 1 FPS. Repetimos o ciclo de 60 quadros 25 vezes. Usamos a opção `--vary` da [cena Vulkan](layer/tests/test_game.cpp) para acrescentar pequenas oscilações, com `--no-catch-up` para evitar que uma travada fosse seguida de uma rajada de quadros. O alvo de saída foi sempre 60 FPS.

Para cada ajuste de frequência rodamos as versões na ordem .3, .4, .4, .3. Consideramos 1.200 dos 1.500 quadros reais de cada execução, a partir do 241º e até o 1.440º. Calculamos a taxa de saída usando as chamadas aceitas pelo driver durante a mesma janela, pelos horários de envio. A tabela traz as medianas de duas execuções por combinação. Os tempos estão em ms.

| Ajuste | Versão | FPS reais | FPS enviados | Envio p50 | Envio p95 | Retorno p95 | FIFO p95 projetado | Intervalo p95 entre envios |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 60 Hz | .3 | 42,76 | 59,92 | 13,851 | 25,159 | 25,272 | 44,32 | 18,87 |
| 60 Hz | .4 | 42,76 | 59,49 | 0,030 | 0,057 | 0,149 | 32,57 | 25,90 |
| 90 Hz | .3 | 42,76 | 59,89 | 14,127 | 24,919 | 25,066 | 34,26 | 18,91 |
| 90 Hz | .4 | 42,76 | 59,90 | 0,029 | 0,053 | 0,132 | 14,02 | 25,68 |

No ajuste de 60 Hz, **o quadro real chegou mais cedo ao driver**. O envio p95 caiu cerca de 25,1 ms, e o modelo de fila projetou uma redução de 11,75 ms até uma atualização elegível. Há um custo de cadência. A taxa de envio caiu cerca de 0,43 FPS em relação à .3, e o p95 dos intervalos entre as chamadas ao driver passou de 18,87 para 25,90 ms. A distância entre chamadas não revela o intervalo entre as imagens vistas pelo jogador.

Repetimos os quatro pares porque houve uma rejeição do driver em cada execução inicial da .3. O [registro dos 16 percursos](validacao/dinamico-v4-1280x800.csv) inclui as repetições. Adotamos o primeiro par válido de cada ajuste e ordem, com 1.500 apresentações reais registradas por execução, sem rejeição na janela, verificação de ordem aprovada, entrada a até 1,5 FPS de 42,76 e saída a até 2 FPS de 60. As verificações de prazo específicas da .4 usam também `check_deck_trace`. Quatro execuções da .3 falharam no critério, três delas com rejeição na janela. No primeiro par de 90 Hz usamos a repetição. Na .4 não houve rejeição em nenhum dos oito percursos. Todos os 9.600 quadros reais das janelas da .4 seguiram pelo caminho direto.

### Percursos com mudanças de cena

Também executamos a sequência do teste portátil, com 180 quadros por trecho em 37 → 44 → 52 → 34 → 30 → 47 → 55 → 59 → 60 → 39 → 30 → 41 FPS. A entrada acelera e desacelera, com pequenas oscilações. Excluímos o primeiro terço e os últimos 20 ms de cada trecho para calcular `real` e `sent` por janela. `max_real_gap_ms` inclui a transição. O [registro dos cinco percursos](validacao/variacao-v4-1280x800.csv) preserva todos os 60 trechos, inclusive duas falhas.

- **Ajuste de 60 Hz, primeira tentativa.** No último trecho, houve um intervalo de 149,415 segundos entre duas chegadas à camada. A janela terminou em 0,67 FPS reais e 0,95 enviados. O processo retomou e encerrou com os 2.160 quadros reais. A maior duração de uma chamada ao driver de apresentação no percurso foi 9,20 ms. A interrupção ficou entre chegadas, fora do intervalo medido pelo p95 de envio. A causa permanece indeterminada.
- **Ajuste de 60 Hz, segunda tentativa.** A maior lacuna foi de 286,7 ms no trecho nativo de 60 FPS. A cena enviou 52,87 FPS nesse trecho, todos reais. A ordem de apresentação passou na verificação, mas a taxa ficou fora da tolerância.
- **Ajuste de 60 Hz, terceira e quarta tentativas.** Os 24 trechos ficaram entre 59,50 e 60,50 FPS de saída. O maior p95 de envio por trecho foi 0,115 ms.
- **Ajuste de 90 Hz.** O percurso completo teve saída de 59,64 a 60,50 FPS e o maior p95 de envio por trecho foi 0,125 ms.

A análise marca `segment_ok=1` quando a taxa de entrada está a até 3 FPS do valor solicitado, a saída a até 5 FPS de 60, sem rejeições e com previsão apenas nos trechos abaixo da meta. O campo `trace_ok` corresponde ao verificador do teste Vulkan. O campo `run_ok` também exige que todos os trechos passem no critério de taxa, inclusive o nativo. A medição usou uma janela de teste oculta no Windows. Não sabemos se essas interrupções ocorreriam no SteamOS.

### Como ler os dados da Radeon

- `real` e `sent` indicam taxas de entrada e envio. `direct_count` conta envios diretos de quadros reais no caminho de geração. `predicted_count` conta previsões. A contagem de nativos é separada do envio direto.
- A marca de tempo do envio vem do ponto imediatamente anterior à chamada ao driver. `submit_p95_ms` usa o percentil 95 dos quadros reais da janela, sem arredondar o tempo de cada quadro antes do cálculo.
- `fifo_p50_ms` e `fifo_p95_ms` são **projeções**, em um modelo de fila com uma imagem por atualização. O modelo percorre as submissões aceitas com 16 fases de tela igualmente espaçadas, reserva 3 ms antes da atualização e pressupõe um mínimo de 0,3 ms para uma cópia direta. Para cada imagem escolhe a próxima atualização elegível, respeitando a ordem. Os percentis usam a segunda metade da sequência e todas as fases. O modelo não observa o Gamescope nem a varredura física.
- O ensaio não mede o botão nem reproduz a carga gráfica de um jogo comercial. Resultados da Radeon, da VM e do simulador têm finalidades diferentes e não devem ser somados.

## ZIP de produção no Linux

O teste usou Debian 13, Mesa lavapipe 25.0.7 e renderização por CPU na máquina virtual. A cena tinha 480×270. As medições dos dois ZIPs usaram tempo real. As contagens e os percentis das janelas de cerca de um segundo estão no [CSV do teste portátil](validacao/portatil-v4.csv). As 236 janelas publicadas incluem o aquecimento. O resumo descarta as duas primeiras janelas de cada rodada para reduzir o efeito do aquecimento.

A instalação em uma conta sem privilégios conferiu o inicializador, a preservação dos perfis com a opção antiga ligada e desligada, uma segunda instalação e a exportação do diagnóstico. Conferimos a troca entre previsão e interpolação em tempo real a 30 e a 44 FPS. A sobrecarga forçada acionou a proteção a 60 Hz e o perfil voltou a gerar com a frequência de teste ajustada para 40 Hz.

| Entrada da cena | Saída mediana em FPS | Mediana dos p95 de envio dos reais |
|---|---:|---:|
| Variável de 30 a 60 | 60,0 | 0,16 ms |
| 35 FPS | 60,15 | 0,16 ms |
| 50 FPS | 59,9 | 0,15 ms |
| 55 FPS | 59,95 | 0,16 ms |
| 59 FPS | 60,0 | 0,16 ms |
| 60 FPS | 60,0 | Nativo |

Cada linha de taxa fixa corresponde a uma execução de 9 segundos. Frações acima de 60 podem aparecer na contagem por janela. A sequência variável de cerca de 36 segundos manteve o mesmo processo durante 37 → 44 → 52 → 34 → 30 → 47 → 55 → 59 → 60 → 39 → 30 → 41 FPS. Após o aquecimento, foram 32 janelas em Real primeiro, uma em nativo e nenhuma em pausa. O driver aceitou 1.297 quadros reais por envio direto e 601 previsões.

### Comparação dentro da versão .4

O comando `python3 medir.py --comparar 44` fez quatro rodadas na ordem desligado, ligado, ligado e desligado. A comparação usa as diferenças entre as medianas dos p95 de cada par. Uma janela fora da tolerância torna a comparação inconclusiva.

- **A 44 FPS**, o tempo até a chamada ao driver diminuiu em média 29,32 ms e o tempo até o retorno diminuiu 29,21 ms. A interpolação convencional precisa esperar pela CPU que simula a GPU nesta bancada. Essa diferença pode ser menor no Deck.
- **A 30 FPS**, a primeira comparação foi inconclusiva. Na terceira rodada a saída caiu para 40,7 e 49 FPS em duas janelas, depois voltou a 60. Repetimos a comparação inteira mais duas vezes. As três tiveram janelas fora da tolerância, portanto não atribuímos um ganho à opção nessa medição de 30 FPS. Depois do aquecimento, a proteção atuou em 7 de 36 janelas sem Real primeiro e em 2 de 36 com a opção ligada.
- **A 59 FPS**, a comparação entre previsão e interpolação ficou inconclusiva porque o modo sem previsão trabalhou em nativo a 59 FPS. O script deixa a redução em branco.

## DirectX 11 pelo DXVK

Usamos o inicializador instalado pelo ZIP, Wine 10.0 e DXVK 2.6. Uma janela D3D11 de 480×270 em Xorg virtual a 60 Hz mostra um quadrado em movimento. O formato é sRGB, salvo o controle em BGRA de `v4e`. O teste confirma que o driver aceitou apresentações e que o processo mudou de modo. A VM usa lavapipe e não possui o painel, a APU ou o Gamescope do Deck.

A cena variável percorreu **30 → 35 → 40 → 44 → 50 → 55 → 59 → 60 → 48 → 39 → 30 FPS**. Cada trecho contém quatro vezes o número de FPS em quadros, com uma rampa inicial. Cada percurso durou uma única execução de 1.960 quadros. Os valores abaixo descartam as duas primeiras janelas por execução. As medianas da saída incluem pausas. O tempo de envio considera janelas com amostras.

| Execução | Fila DXVK | Saída mediana | Janelas em pausa | Mediana dos p95 de envio |
|---|---|---:|---:|---:|
| v4a | Padrão | 57,1 FPS | 8 de 43 | 3,48 ms |
| v4b | Curta | 60,0 FPS | 2 de 42 | 1,60 ms |
| v4g | Curta | 59,75 FPS | 4 de 42 | 1,58 ms |
| v4h | Padrão | 59,7 FPS | 8 de 41 | 1,66 ms |

Os quatro percursos tiveram trechos nativos perto de 60 e voltaram a prever quando a entrada caiu. As pausas vieram da proteção por custo de GPU. Na primeira janela da primeira passagem, o p95 de envio chegou a **5.064 ms** com o renderizador por CPU. Mesmo depois do aquecimento houve uma janela com p95 até o retorno do driver de cerca de **1.298 ms**. As medianas não descrevem essas travadas. A fila curta continua opcional. A máquina virtual, a ordem das execuções e o aquecimento dos shaders limitam a comparação.

As oito execuções restantes usaram taxas fixas de 30, 44, 59 e 60 FPS. Todas tiveram mediana de 60 FPS de saída após o aquecimento. A entrada de 30 FPS com fila padrão teve duas janelas em pausa, depois voltou à previsão. A 60 reais houve apenas quadros nativos. As [259 janelas completas](validacao/dxvk-v4.csv) incluem o aquecimento e os intervalos de sobrecarga.

## DirectX 12 pelo VKD3D-Proton

No mesmo ambiente, executamos uma cena D3D12 de 480×270 com o formato RGBA8 UNORM, VKD3D-Proton 3.2.0 e DXGI do DXVK 2.6. O teste verificou o valor de `VKD3D_SWAPCHAIN_LATENCY_FRAMES` dentro do processo. Com a fila curta ligada, esse valor era 1. As [76 janelas de telemetria](validacao/vkd3d-v4.csv) incluem as duas primeiras de cada rodada. A tabela resume as demais.

| Entrada | Fila solicitada | Janelas após aquecimento | Saída mediana | Mediana dos p95 de envio |
|---|---|---:|---:|---:|
| 30 FPS | Curta | 9 | 60,0 FPS | 1,69 ms |
| 44 FPS | Padrão | 9 | 60,0 FPS | 1,63 ms |
| 59 FPS | Padrão | 9 | 60,0 FPS | 1,71 ms |
| Variável | Curta | 41 | 60,0 FPS | 1,66 ms |

A quarta execução percorreu as mesmas 11 taxas do teste D3D11 em 44 segundos, com 1.960 quadros reais. Depois do aquecimento, a saída ficou entre 59,1 e 60,6 FPS por janela. Foram 37 janelas em Real primeiro e quatro em nativo, sem pausa por sobrecarga. Registramos 1.669 envios diretos, 602 previsões e dois preenchimentos pulados. A primeira janela da execução, antes do aquecimento, teve 47,5 FPS de saída. A mediana de envio considera janelas com amostras. O número de execuções é pequeno e as cenas são diferentes. Uma comparação entre APIs ou ajustes de fila no aparelho exigiria o mesmo jogo e as mesmas condições.

## Testes Vulkan e instalação

Usamos o código final com a instrumentação de teste em uma VM Linux. A bateria tem 75 cenários e uma verificação do inicializador, com 47 cenários do perfil do Deck. Fizemos uma passagem com validação de sincronização e outra sem ela. Na primeira, cada segundo simulado durou três segundos reais. Na segunda, cada segundo simulado durou dois. Isso permite testar a ordem dos eventos com renderização por CPU. Os tempos dessas passagens são do relógio simulado e servem para verificar a lógica.

A tela Xvfb normal ofereceu 24 bits. Repetimos os três casos que exigiam cor de 10 bits por canal em uma tela Xvfb de 30 bits. O teste controla a ordem das apresentações, as decisões de previsão, os prazos e o retorno ao modo nativo. Doze cenários também verificam a direção do movimento nas imagens. Há casos de recriação da cadeia de apresentação, troca da preferência em execução, previsão indisponível e fila bloqueada.

**As duas passagens tiveram 76 de 76 cenários aprovados.** A validação não registrou erros nem avisos. As duas passagens terminaram o cenário de taxa variável em 40,9 FPS de entrada e 59,9 de saída. No cenário de custo elevado, com 18 ms simulados para a geração, a última janela teve 41,0 FPS reais e 58,5 ou 59,5 enviados. No teste a 59 FPS o controlador fez uma previsão na última janela de cada passagem. O teste a 60 FPS permaneceu nativo.

O [registro de cada cenário](validacao/vulkan-v4.csv) indica o resultado de cada passagem. Quando há telemetria, os números representam a última janela, que pode incluir transições. Os prefixos `checks` e `timing` identificam as passagens com e sem validação. Os campos `repeats` ficaram vazios porque nenhum caso precisou ser repetido após uma falha.

Também foram aprovados os 47 testes Python e 14 testes do painel, a verificação de tipos e a compilação do painel. Testamos o painel compilado com respostas simuladas do plugin em português e em inglês. O teste de instalação usou a biblioteca de produção, sem a instrumentação de reprodução Vulkan. Os ZIPs do plugin e do teste portátil incluem a mesma biblioteca.

## Como repetir

1. Para testar no Deck, use o [ZIP do teste portátil](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.4/DeckFG-Teste-v0.6.0-deck.4.zip) no modo Desktop. Confira a frequência da tela e siga o [guia do teste](bench/LEIA-ME.md). Use `python3 medir.py --variar` e `python3 medir.py --comparar 44`.
2. Para testar o plugin, siga a [instalação no Decky](README.md#como-instalar-no-steam-deck). Mantenha os gráficos e a cena e altere só uma opção de cada vez. Registre as taxas reais antes de comparar. Filme o controle e a tela para avaliar o atraso físico.
3. Para reproduzir a parte automatizada, siga os [comandos de compilação e testes](README.md#compilar-e-testar). Use as dependências fixadas em `scripts/build-layer.sh`. Nesta execução a compilação cruzada foi feita com Zig 0.16.0 para Linux x86-64 com glibc 2.31. O empacotamento e os testes de instalação rodaram no Linux.

A [validação anterior](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.3/VALIDACAO.md) documenta a versão .3. Para conferir o pacote publicado, compare o resultado de `sha256sum` com [SHA256SUMS.txt](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.4/SHA256SUMS.txt).
