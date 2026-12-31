# Teste local do ZeroFG no Steam Deck

Este ZIP opcional abre uma cena Vulkan com um quadrado em movimento. Use o **modo Desktop** do Deck em SDR, de preferência a 60 Hz.
A cena usa a mesma biblioteca Linux do plugin. A camada é carregada somente no processo do teste. Não é preciso instalar o Decky, configurar jogos ou usar `sudo`.

1. Extraia a pasta inteira para uma pasta gravável, por exemplo `Downloads`.
2. Abra a pasta `DeckFG-Teste` no Dolphin. Clique com o botão direito em uma área vazia e escolha **Abrir terminal aqui**.
3. Execute `python3 medir.py --comparar 44`. Escolha qualquer taxa de 30 a 59 no lugar de 44. Deixe a janela visível. São quatro rodadas de 9 segundos com **Real primeiro** na ordem **desligado → ligado → ligado → desligado**. O perfil de 60 FPS dinâmicos fica ativo nas quatro rodadas. Para interromper, use Ctrl+C no terminal.
4. Leia o resumo no terminal. O arquivo `resultado-deck-*.json` fica ao lado do script, com as amostras de cada execução. Para remover o teste, basta apagar a pasta extraída.

## Limite do próprio ZeroFG a 60 Hz

Use `python3 medir.py --limite 30 --size 1152x720 --segundos 60` e depois troque 30 por 40. A cena roda sem controle de taxa próprio. O script configura o limite individual da camada, verifica o teto informado e registra os envios úteis, as janelas com pelo menos 58/s e as lacunas. A opção antiga `--fps 30` controla a fonte e mantém o ZeroFG em Livre. Para uma segunda resolução use `--size 1280x800`. A janela em 1152×720 não ativa o FSR do Gamescope.

As janelas com duração de 900 a 1.100 ms entram na proporção de segundos com pelo menos 58 envios úteis/s, normalizados pela duração. O JSON preserva também as demais janelas, inclusive as duas iniciais. O resumo informa a taxa útil sobre todo o tempo de jogo observado após o aquecimento. Mantenha o menu fechado. Nenhum desses dados comprova a exibição no painel ou a latência dos controles.

## Comparação entre 30 e 59 FPS

Use `python3 medir.py --comparar 30` ou o atalho anterior `python3 medir.py --comparar-30` para testar a 30 FPS. O resumo compara a interpolação convencional (`fill`) com o envio do quadro real seguido de previsão (`predict`). Cada rodada precisa ter pelo menos duas janelas após o aquecimento. Todas elas devem ficar a no máximo 1,5 FPS da taxa de entrada escolhida e entre 58 e 62 FPS de saída, com o modo esperado e amostras de envio. Cada rodada com Real primeiro precisa registrar envios diretos e pelo menos uma previsão. Se isso falhar, o script grava o relatório e indica **comparação inconclusiva**. Repita com a tela a 60 Hz, sem outros jogos em execução, ou tente `python3 medir.py --comparar 44 --size 960x600`.

De 57 a 59 FPS, o modo sem Real primeiro pode permanecer nativo. Nesse caso o teste mostra as taxas, mas deixa a redução de tempo em branco. Para observar a entrega perto do limite, use `python3 medir.py --fps 55 58 59 60 --segundos 20`.

A redução é a média das diferenças entre os dois pares de rodadas, sempre calculada com a opção desligada menos ligada. Um valor positivo indica envio mais cedo. Um valor negativo indica maior atraso de envio. A comparação de apresentação só aparece se houver retorno do driver em todas as janelas analisadas.

## Quando o FPS fica variando

Use `python3 medir.py --variar`. Durante cerca de 36 segundos, a mesma cena passa por **37 → 44 → 52 → 34 → 30 → 47 → 55 → 59 → 60 → 39 → 30 → 41 FPS**. Ela muda de velocidade gradualmente e varia o tempo entre quadros. O teste mantém o histórico do ZeroFG durante as mudanças. Com `--variar`, o parâmetro `--segundos` define a duração aproximada da sequência inteira.

O terminal mostra os FPS reais e enviados em cada janela. Observe se a geração retoma quando o jogo volta a ficar abaixo da meta. Ao chegar a 60, o modo nativo é esperado. Se aparecer `busy`, o motivo aparece entre parênteses. As primeiras duas amostras ficam no JSON, mas em execuções com quatro ou mais amostras o resumo as exclui para reduzir o efeito do aquecimento.

## Outras taxas

Execute `python3 medir.py` sem argumentos para testar 30, 35, 40, 44, 45, 50, 55, 59 e 60 FPS em 1280×800, por 9 segundos em cada taxa. Para testar o OLED mantido a 90 Hz ou observar uma única taxa por mais tempo, use um dos comandos abaixo.

```sh
python3 medir.py --hz 90
python3 medir.py --fps 44 --segundos 20
python3 medir.py --fps 30 45 --segundos 20
python3 medir.py --size 1280x720 --fps 40
```

O parâmetro `--hz` informa a frequência da tela à camada. O script não altera a frequência física nem o limite de energia.
A meta é o menor valor entre 60 e a frequência informada. Feche jogos antes do teste e mantenha o mesmo perfil de energia ao comparar resultados.

## Como ler

- **Reais → enviados** são as medianas das taxas que chegaram à camada e saíram para o driver em janelas de aproximadamente um segundo. O compositor pode mostrar menos. O resumo descarta os dois primeiros relatórios de cada taxa quando existem pelo menos quatro.
- **Envio p95 típico** é a mediana dos percentis 95 das janelas que tiveram amostras. Mede da entrada da apresentação do quadro real até a chamada ao driver. O pedido pode chegar antes de a GPU terminar o quadro. O semáforo Vulkan só permite a exibição após a conclusão da cópia.
- **Reais enviados direto** e **previsões enviadas** somam os pedidos aceitos pelo driver após o aquecimento. Uma entrada de 59 FPS pede em média uma previsão por segundo a 60 Hz. Podem ocorrer janelas sem nenhuma previsão.
- **Retorno do driver** inclui o tempo que a chamada levou para retornar. **Apresentação** usa a confirmação do driver quando disponível. O JSON traz também o maior p95 de envio observado e a espera após o sinal da GPU. Para o quadro real enviado direto, essa espera vale zero. Um valor nulo indica ausência de amostra.
- **Geração na GPU** mede o trecho do trabalho gráfico dedicado ao quadro gerado quando a fila oferece contadores de tempo. **Até a confirmação de conclusão** inclui também o trabalho pendente do jogo, a fila e o tempo até a CPU observar o fim. As duas métricas usam a mediana dos p95 das janelas com amostras.
- **Janelas em pausa** separa os motivos da redução temporária para quadros reais. `gpu` indica geração cara, `queue` indica acúmulo ou demora na conclusão, `display` indica demora na apresentação e `image` indica indisponibilidade de uma imagem extra. Cada janela resume o estado no fim do intervalo.
- **Janelas com movimento simplificado** conta os intervalos ativos em que o motor reduziu o detalhe do cálculo de movimento após sobrecarga da GPU. A resolução de saída não muda. A mudança aparece em `reduced_flow` no JSON.
- **Modos** contam janelas em previsão (`predict`), interpolação (`fill`), taxa nativa (`native`), preparação (`warming`), recuperação da fila ou da GPU (`busy`) e taxa de entrada muito baixa (`slow`). Em modo nativo é normal não haver medição de envio pelo interpolador.
- **Pulados** soma os preenchimentos descartados nas janelas incluídas. Se houver muitas pausas, repita com resolução menor e verifique o limite de energia.

O teste não simula a carga de um jogo comercial nem mede a latência entre o botão e o painel. O compositor do modo Desktop pode se comportar de forma diferente do modo Jogo.
Para comparar a resposta de um título real, consulte a seção de métricas do README do plugin.

Na versão .5, `janelas_com_fase_estavel` conta quantas janelas após o aquecimento terminaram com **Real primeiro** e confirmações de apresentação estáveis a 60 Hz. Zero é esperado em 90 Hz ou sem confirmações regulares. Esse contador não mede o atraso do controle.

Para a versão .6, use tela a 60 Hz e rode `python3 medir.py --variar`. Em `camada_mediana_p95_ms`, cada amostra mede o tempo que o jogo passa na camada até terminar o controle de ritmo. O resumo é a mediana dos p95 das janelas. `reais_sem_copia_por_fila` soma as vezes em que o jogo enviou um quadro original diretamente porque a cópia anterior ainda usava o recurso. Se o painel de FPS do ZeroFG sumir por um único quadro, pode ter sido esse desvio. Nenhuma dessas medidas inclui a resposta física da tela.

## Cadência na .13

No JSON, `resumo.cadencia` separa envios úteis de cópias por erro. O percentual na meta conta janelas de 900 a 1.100 ms entre 59 e 61 envios úteis/s depois do aquecimento. Uma janela com menu é excluída inteira. `menu_ms` registra o tempo de menu amostrado. Os percentis são máximos por janela. A maior sequência conta lacunas consecutivas acima de 25 ms.

O primeiro extra e a recuperação partem da saída de uma pausa. Recuperar exige três intervalos consecutivos de 250 ms com ao menos 14 envios úteis em cada. Um campo nulo indica falta de observação. A confirmação dos reais é insuficiente para determinar a exibição dos extras ou a latência dos controles.
