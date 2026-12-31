# Receptor local do ZeroFG

Use somente em uma rede de confiança. O PC inicia uma conexão TCP para o IP privado do Deck na porta 39761 e apresenta o certificado do PC na sessão TLS. O receptor não abre uma porta de entrada no Windows. Não configure redirecionamento de porta no roteador.

## Primeiro uso

Em outro computador, extraia o ZIP do receptor para uma pasta pessoal fora da nuvem. Use Python 3.11 ou superior e OpenSSL 3. No Windows, o OpenSSL incluído no Git para Windows também serve. Em um terminal na pasta extraída, use `python -I -B client.py pair`. Se já existe o atalho **Parear ZeroFG** no Windows, basta abri-lo.

1. No Deck, vá para **… → Decky → ZeroFG · Deck → Avançado → Parear PC**. O pedido fica aberto por três minutos. O plugin procura uma interface Ethernet ou Wi-Fi com IPv4 privado.
2. Digite no PC o IP mostrado no Deck. Compare os quatro grupos de caracteres e toque em **Os códigos são iguais** no Deck somente se todos coincidirem. Se houver divergência, cancele. Aguarde a confirmação no PC.
3. Deixe o coletor rodando. Para executar em primeiro plano, use `python -I -B client.py watch`. Quem já instalou a inicialização automática no Windows pode pular esse comando. O ZIP público não instala nada no sistema.
4. Abra o jogo, vá a **Avançado → Relatórios deste jogo** e ligue. Após a primeira partida, confira os contadores no painel e o arquivo `dados/resumo.json` no PC. Em computadores sem inicialização automática, execute o receptor novamente após reiniciar.

O PC consulta o endereço informado a cada 45 segundos. Com vários relatórios pendentes, busca até quatro de cada vez. Para evitar mudanças de IP, prefira uma reserva DHCP no roteador. Se o endereço mudar, aguarde o fim dos envios antes de mudar de rede, desfaça o pareamento e repita as etapas. Separação entre clientes Wi-Fi, outra sub-rede ou bloqueio de conexões no Deck podem impedir o pareamento.

## Atualizar o receptor

Pare o receptor conforme as instruções abaixo. Extraia o conteúdo de `ZeroFG-Receptor` do ZIP da .17 na pasta que já contém `client.py`. Mantenha `dados` e os atalhos. Remova o arquivo de parada que criou e reinicie o receptor. A atualização pelo Decky é independente. O receptor .17 lê relatórios anteriores e preserva o pareamento. Os receptores antigos recebem as métricas que conhecem. Um relatório já retirado pelo receptor antigo não volta à fila para ganhar os campos adicionais.

## Diagnóstico da .17

O receptor tenta `pull5` e negocia uma versão anterior se o servidor antigo encerrar a conexão ao receber a operação desconhecida. O formato 5 acrescenta `diagnostics.pacing` ao resumo e agrupa os dados por perfil. O limite `real_cap` vale 0 para Livre, 30 ou 40 para limite fixo e nulo quando desconhecido. Alterações de limite, resolução ou preferências de fila separam lotes.

- `dxvk_launch` e `vkd3d_launch` indicam pedido de fila curta (`requested`), configuração externa preservada (`preserved`), opção desligada (`off`) ou informação ausente (`unknown`). São decisões do inicializador. O jogo pode usar outro backend. Nenhum valor de configuração externa é transmitido.
- `drain`, `fifo`, `motion`, `jitter`, `cost` e `probe` separam, respectivamente, esvaziamento da fila, ocupação estimada, movimento inseguro, intervalo irregular, custo e teste de recuperação. Somados, explicam as omissões intencionais do mesmo conjunto de janelas.
- `prepare_mean_ms` mede a preparação após o retorno do real até a chamada de envio da previsão. `completion_mean_ms` mede desse envio até a observação da conclusão pela CPU. A segunda parcela inclui a fila, o trabalho da GPU e a espera da CPU. `inline_late` conta as previsões já atrasadas que dispensaram a passagem para outra thread.
- `real_extra_mean_ms` e `extra_real_mean_ms` medem os dois sentidos da cadência entre chamadas ao driver. Os sufixos `_long` contam lacunas acima de 25 ms. `ge58_pct` mede as janelas elegíveis com pelo menos 58 envios úteis/s. Os resultados usam apenas relatórios com a nova extensão.

## Cadência da .13

O PC tenta `pull4` e aceita as projeções anteriores quando o Deck não reconhece a operação. Os relatórios continuam opcionais por jogo, com o mesmo pareamento. O formato 4 acrescenta `diagnostics.cadence` ao resumo por versão e faixa de FPS. Um menu detectado exclui a janela inteira. `menu_ms` soma somente a duração observada do menu, no resumo por versão.

- `useful_fps` usa o tempo de jogo amostrado e exclui cópias por erro. `target_window_pct` conta janelas de 900 a 1.100 ms com 59 a 61 envios úteis/s. `display_fps` permanece nulo sem provas de exibição dos extras.
- `planned` soma os desfechos de cada extra. `sent` indica envio concluído, `repeats` indica cópia e `lost_*` separa as perdas. `busy_ms` mede a pausa. `first_extra_ms` e `recovery_ms` medem a partir da saída da pausa até o primeiro extra e até três intervalos seguidos de 250 ms com ao menos 14 envios úteis cada. Zero indica ausência de observação conclusiva.
- `over25_per_min` e `over33_per_min` contam intervalos maiores que 25 e 33,33 ms por minuto amostrado. `run` é a maior sequência observada acima de 25 ms. `gap_p95_us` e `gap_p99_us` são os maiores percentis de uma janela, em microssegundos.
- `two`, `three` e `four` contam limites efetivos de busca gravados pelo motor. As médias `gpu_mean_ms0` a `gpu_mean_ms3` correspondem a grade completa com par contínuo, completa sem continuidade, reduzida com par contínuo e reduzida sem continuidade. Só aparecem com amostras de GPU.

O PC recebe amostras periódicas. Uma recuperação pode ocorrer fora das janelas coletadas. Para uma sequência contínua, use o teste portátil.

## Sequências da .12

Em `dados/resumo.json`, procure a versão, `by_fps`, a faixa (por exemplo `28to33`), `diagnostics` e `sequence`. A faixa descreve os FPS da janela observada. Uma previsão concluída após o horário planejado de envio entra no grupo `late`. As demais entram em `ontime`. Só há par se a camada observou também uma aquisição com prazo positivo e o envio do próximo real na geração ativa, sem intervalo superior a 50 ms.

- Compare `late_wait_pct` e `ontime_wait_pct` junto com o número de pares. Uma espera significa que a aquisição seguinte levou ao menos 2 ms. O agrupamento mostra associação. A causa pode estar no próprio jogo ou no compositor.
- Os p95 de envio do real seguinte usam a entrada dele na camada como origem. O fim das operações de fila (`queue_end_p95_ms`) só aparece se houver amostras da extensão Vulkan. Nenhum desses tempos mede a resposta do botão até o pixel.
- `repeated_frames` contabiliza cópias por erro depois da reserva de imagem. `direct_rgba_frames` conta previsões com escrita direta. `short_frames` e `medium_frames` indicam a seleção de dois e três passos. O motor ainda pode exigir busca completa se o histórico não puder ser reutilizado.

As versões anteriores recebem uma projeção validada dos dados. Só saem do Deck contagens e tempos agregados em campos conhecidos.

## Diagnóstico da .11

No arquivo `dados/resumo.json`, selecione a versão e veja `by_fps → 28to33 → diagnostics` para a faixa próxima de 30 FPS. O resumo geral pode misturar momentos em que a GPU ficou livre e momentos de sobrecarga.

- Os tempos de aquisição distinguem consulta imediata, prazo finito e espera ilimitada. `queue_lock` mede o acesso conjunto à fila e à cadeia de imagens na apresentação. `synthetic_driver` e `synthetic_late` separam o tempo da chamada ao driver do atraso para iniciá-la.
- `feedback_window_pct` e `phase_locked_window_pct` indicam a proporção de janelas com confirmação do driver e com fase estável. O sinal pode estar ausente. As etapas de GPU agrupam preparação da pirâmide, busca e composição com a cópia final. São amostras, uma a cada oito previsões quando há suporte.
- `recovery_probes` conta as sondagens e `recovery_hits` as recuperações observadas. Uma troca de cena também pode acelerar o jogo. Em `budget`, `false_alarms` são alertas de atraso em previsões que terminaram a tempo e `late_missed` são atrasos sem alerta. O cálculo é observacional.

## Dados e remoção

O resumo usa apenas contagens e estatísticas de desempenho. `near_30` separa as amostras com 28 a menos de 33 FPS reais. `median_of_medians` dá peso igual a cada relatório. `max_report_p95` indica o maior p95 entre relatórios. Tempos de exibição ausentes não entram no cálculo. As medidas não vão do botão até a tela.

Cada relatório fica em `dados/relatorios`. O receptor conserva até mil arquivos por até 30 dias, com limpeza ao receber dados ou uma vez ao dia enquanto estiver rodando. Para reconstruir o resumo use `python -I -B client.py summary`. Se compartilhar algo, prefira o resumo. Não compartilhe `deck.json`, `pc.key` ou a pasta inteira.

O Deck só libera os resumos ao certificado aprovado. A confirmação visual usa os primeiros 16 dígitos hexadecimais da impressão SHA-256. As conexões seguintes conferem a impressão completa. O PC também confere um segredo aleatório do pareamento. Se perder acesso a um aparelho, use **Desparear PC** no Deck. Isso apaga a autorização e os relatórios pendentes de todos os jogos. No PC, pare o receptor e remova a pasta `dados` para apagar o histórico e o vínculo local.

Para parar o receptor em primeiro plano, use Ctrl+C. Para o receptor em segundo plano, crie um arquivo vazio chamado `parar` sem extensão dentro da pasta `dados` e aguarde até um minuto. Para não iniciar no próximo login, remova o atalho **ZeroFG Receptor** da pasta aberta por Win+R → `shell:startup`. Para reativar, remova `parar` e inicie o receptor novamente.
