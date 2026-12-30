# Receptor local do ZeroFG

Use somente em uma rede de confiança. O PC inicia uma conexão TCP para o IP privado do Deck na porta 39761 e apresenta o certificado do PC na sessão TLS. O receptor não abre uma porta de entrada no Windows. Não configure redirecionamento de porta no roteador.

## Primeiro uso

Em outro computador, extraia o ZIP do receptor para uma pasta pessoal fora da nuvem. Use Python 3.11 ou superior e OpenSSL 3. No Windows, o OpenSSL incluído no Git para Windows também serve. Em um terminal na pasta extraída, use `python -I -B client.py pair`. Se já existe o atalho **Parear ZeroFG** no Windows, basta abri-lo.

1. No Deck, vá para **… → Decky → ZeroFG · Deck → Avançado → Parear PC**. O pedido fica aberto por três minutos. O plugin procura uma interface Ethernet ou Wi-Fi com IPv4 privado.
2. Digite no PC o IP mostrado no Deck. Compare os quatro grupos de caracteres e toque em **Os códigos são iguais** no Deck somente se todos coincidirem. Se houver divergência, cancele. Aguarde a confirmação no PC.
3. Deixe o coletor rodando. Para executar em primeiro plano, use `python -I -B client.py watch`. Quem já instalou a inicialização automática no Windows pode pular esse comando. O ZIP público não instala nada no sistema.
4. Abra o jogo, vá a **Avançado → Relatórios deste jogo** e ligue. Após a primeira partida, confira os contadores no painel e o arquivo `dados/resumo.json` no PC. Em computadores sem inicialização automática, execute o receptor novamente após reiniciar.

O PC consulta o endereço informado a cada 45 segundos. Com vários relatórios pendentes, busca até quatro de cada vez. Para evitar mudanças de IP, prefira uma reserva DHCP no roteador. Se o endereço mudar, aguarde o fim dos envios antes de mudar de rede, desfaça o pareamento e repita as etapas. Separação entre clientes Wi-Fi, outra sub-rede ou bloqueio de conexões no Deck podem impedir o pareamento.

## Dados e remoção

O resumo usa apenas contagens e estatísticas de desempenho. `near_30` separa as amostras com 28 a menos de 33 FPS reais. `median_of_medians` dá peso igual a cada relatório. `max_report_p95` indica o maior p95 entre relatórios. Tempos de exibição ausentes não entram no cálculo. As medidas não vão do botão até a tela.

Cada relatório fica em `dados/relatorios`. O receptor conserva até mil arquivos por até 30 dias, com limpeza ao receber dados ou uma vez ao dia enquanto estiver rodando. Para reconstruir o resumo use `python -I -B client.py summary`. Se compartilhar algo, prefira o resumo. Não compartilhe `deck.json`, `pc.key` ou a pasta inteira.

O Deck só libera os resumos ao certificado aprovado. A confirmação visual usa os primeiros 16 dígitos hexadecimais da impressão SHA-256. As conexões seguintes conferem a impressão completa. O PC também confere um segredo aleatório do pareamento. Se perder acesso a um aparelho, use **Desparear PC** no Deck. Isso apaga a autorização e os relatórios pendentes de todos os jogos. No PC, pare o receptor e remova a pasta `dados` para apagar o histórico e o vínculo local.

Para parar o receptor em primeiro plano, use Ctrl+C. Para o receptor em segundo plano, crie um arquivo vazio chamado `parar` sem extensão dentro da pasta `dados` e aguarde até um minuto. Para não iniciar no próximo login, remova o atalho **ZeroFG Receptor** da pasta aberta por Win+R → `shell:startup`. Para reativar, remova `parar` e inicie o receptor novamente.
