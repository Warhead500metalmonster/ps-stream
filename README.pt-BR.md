<p align="center">
  <img src="docs/banner.svg" width="100%" alt="PS Stream: PS5 Remote Play para Windows, feito para Wi-Fi fraco">
</p>

<p align="center">
  Um cliente de Uso remoto do PS5 para Windows que permite ligar e desligar áudio e vídeo separadamente.<br>
  Jogue na sua TV e ouça o jogo no seu PC, ou transmita para o Discord.
</p>

<p align="center">
  <a href="../../releases/latest"><img alt="Último lançamento" src="https://img.shields.io/github/v/release/Warhead500metalmonster/ps-stream?style=flat-square&label=release&color=0070d1"></a>
  <a href="../../releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/Warhead500metalmonster/ps-stream/total?style=flat-square&color=0070d1"></a>
  <a href="../../actions/workflows/release.yml"><img alt="Build" src="https://img.shields.io/github/actions/workflow/status/Warhead500metalmonster/ps-stream/release.yml?branch=main&style=flat-square&label=build"></a>
  <img alt="Windows 10 e 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-555?style=flat-square">
  <a href="LICENSE"><img alt="Licença: AGPL-3.0" src="https://img.shields.io/badge/license-AGPL--3.0-555?style=flat-square"></a>
</p>

<p align="center">
  <a href="../../releases/latest"><b>⬇ Baixar para Windows</b></a>
  &nbsp;·&nbsp; <a href="#primeiros-passos">Primeiros passos</a>
  &nbsp;·&nbsp; <a href="#recursos">Recursos</a>
  &nbsp;·&nbsp; <a href="#avisos-legais">Avisos legais</a>
</p>

![PS Stream com áudio ligado](docs/play.png)

## Por quê

Se você joga na TV e usa o Discord no PC, a forma comum de trazer o áudio do jogo para o PC é abrir um cliente completo de Uso remoto. Isso desperdiça CPU e Wi-Fi com um vídeo que você nem está assistindo. O PS Stream pode pular o vídeo.

## Recursos

- **Modo apenas áudio.** O vídeo não é decodificado e o app solicita ao PS5 o menor fluxo possível.
- **Vídeo sob demanda.** Ligue o vídeo quando quiser transmitir no Discord e selecione a janela "PS Stream - Vídeo". Pressione `F11` nessa janela, ou maximize-a, para tela cheia. Em uma sessão iniciada com vídeo, desligar o vídeo apenas oculta a janela enquanto o som continua tocando, então ligá-lo de volta é instantâneo. Se o som continuar falhando com o vídeo oculto, o app reconecta apenas com som, o que é bem mais leve para o Wi-Fi. Ligar o vídeo após iniciar apenas com som reconecta a sessão, o que leva cerca de 8 segundos porque o PS5 precisa desse tempo para encerrar a conexão anterior. O app abre do jeito que você o deixou, então iniciar com vídeo evita essa espera.
- **Simples por padrão.** Dois botões grandes, uma opção **Apenas áudio** e cinco predefinições de qualidade, de 360p a 0,5 Mbps até 1080p 60 FPS a 50 Mbps. Para definir resolução, taxa de quadros, bitrate e codec manualmente, use **Personalizada** ou **Configurações avançadas**.
- **Menos dados para a mesma imagem.** Onde sua placa de vídeo decodificar H.265, todas as predefinições o utilizam, o que também permite que a imagem se recupere de um quadro perdido sem travar. **Equilibrada** usa 720p em até 6 Mbps, assim como no H.264, mas com imagem mais limpa. **Alta** usa 1080p 60 a 12 Mbps em vez de 20 Mbps do H.264, com qualidade equivalente. Menos dados no Wi-Fi significa menos perdas. Em PCs sem decodificação H.265, as predefinições continuam em H.264.
- **Feito para Wi-Fi fraco.** Pensado para quem não pode usar cabo ou rede 5 GHz. Pausa as buscas de Wi-Fi em segundo plano do Windows enquanto conectado e mantém o PC acordado. O buffer de áudio cresce conforme as falhas do seu Wi-Fi, até 0,4 s com vídeo e 0,5 s no modo apenas áudio. Uma falha isolada aumenta pouco o buffer, ele encolhe novamente em minutos quando o Wi-Fi estabiliza, e cada sessão começa com no máximo 0,2 s. Após um engasgo, o som acumulado é descartado para não ficar atrasado em relação à imagem, alcançando o tempo real sem um segundo silêncio. Em Wi-Fi com perda de pacotes, ele reenvia o que se perdeu, pede uma nova imagem limpa ao PS5 quando algum quadro falha no caminho e reconecta sozinho se o fluxo ficar mudo por 15 segundos. Também avisa quando o roteador muda de canal Wi-Fi.
- **Mostra qual lado do Wi-Fi está com problema.** O fluxo passa pelo Wi-Fi duas vezes: do PS5 ao roteador e do roteador ao seu PC. Enquanto conectado, o app verifica o lado do PC uma vez por segundo com um pequeno ping até o roteador. Quando o vídeo trava, ele informa se o Wi-Fi do PC está bom e o problema está entre o PS5 e o roteador, e após 2 minutos assim, avisa que reiniciar o roteador geralmente resolve.
- **Controles de áudio.** Escolha o dispositivo de saída e o atraso máximo, e ajuste o volume direto na aba Jogar.
- **Números da conexão em tempo real.** Clique em **Detalhes** para ver tempo conectado, ping, cortes de áudio, taxa de quadros do vídeo e quadros perdidos.
- **Conecta sozinho.** Procura o PS5 cerca de uma vez por segundo e conecta assim que ele responde. Se o PS5 estiver em modo de repouso, o app envia um sinal para acordá-lo. Você pode desativar isso em **Acordar PS5** nos Ajustes. Ele também reencontra o console se o roteador mudar o endereço IP.
- **Roda em segundo plano.** Minimiza para a bandeja do sistema, pode iniciar com o Windows, lembra a posição das janelas e, ao abrir uma segunda vez, traz a janela já em execução.
- **Atalhos globais.** `Ctrl+Alt+F9` para áudio, `Ctrl+Alt+F10` para vídeo e `Ctrl+Alt+F8` para silenciar. Você pode alterá-los.
- **Jogue com qualquer controle no PC.** Ative **Controle no PC** nos Ajustes para jogar com um controle de Xbox, DirectInput ou outro conectado ao PC. Controles que o SDL não reconhece usam um mapeamento genérico, então alguns botões podem variar. Back + Start funciona como o botão PS, e Back + Y como o touchpad.
- **Silenciamento instantâneo.** Silencie pelo ícone de alto-falante ou pelo atalho. A conexão permanece aberta, então o som volta na hora.
- **Avisos de conexão.** O app avisa quando o Wi-Fi não está dando conta e oferece reduzir a qualidade do vídeo. Na bandeja, notifica quando a conexão cai ou retorna.
- **Interface em turco, inglês e português brasileiro.**

## Primeiros passos

Você precisa do Windows 10 ou 11 (64 bits), um PS5 na mesma rede e um navegador web para fazer login.

1. Baixe o zip mais recente em [Lançamentos](../../releases/latest) e extraia-o.
2. Abra `PS Stream.exe`. Mantenha a pasta completa, pois o app precisa dos arquivos em `dist`. O Windows pode exibir um aviso porque o app não tem assinatura digital. Clique em **Mais informações** e depois em **Executar assim mesmo**.
   - Um tour rápido mostra onde tudo fica. Clique em **Pular tour** se não precisar, e reveja quando quiser em **Mostrar tour** nos Ajustes.
3. Na aba **Pareamento**:
   - O app procura o seu PS5. Se não encontrar, digite o endereço IP do console.
   - Clique em **Entrar com a PSN** e faça login na página da Sony no seu navegador. Sua senha vai apenas para a Sony. Enquanto aguarda, o app verifica a barra de endereços do navegador e a área de transferência em busca do endereço de redirecionamento da Sony e vincula sua conta quando ele aparece. Se não vincular, copie o endereço da barra de endereços.
   - No PS5, acesse **Configurações > Sistema > Uso remoto > Vincular dispositivo** e digite o código de 8 dígitos no app. O pareamento começa sozinho.
4. Clique em **Ligar** em **Áudio** ou **Vídeo**.

Você só pareia uma vez. Depois disso, o áudio inicia ao abrir o app, e você pode ligar o vídeo sempre que precisar. Para escolher manualmente toda vez, desative **Áudio ao iniciar** nos Ajustes.

![Página de pareamento](docs/pair.png)

## Ajustes

![Página de ajustes](docs/settings.png)

O endereço do PS5 e o ID da conta ficam salvos até você excluí-los. Para usar outra conta, clique em **Excluir** na aba Pareamento, faça login novamente e pareie. Ajustes, dados de pareamento e um log ficam salvos em `%APPDATA%\PSStream`. O log (`log.txt`) é o primeiro lugar para olhar se algo der errado, e **Abrir logs** nos Ajustes leva direto até lá. Logs antigos são movidos para a pasta `eski loglar` ao lado, guardando cerca de um mês de histórico, e cada sessão termina com uma linha `Session summary`. Se o app fechar inesperadamente, um dump de erro é salvo na mesma pasta.

Se a imagem ficar travando em um loop de 3 quadros, o app oferece **Aumentar qualidade**: um bitrate muito baixo não deixa margem para o PS5 recuperar um quadro perdido. Se estiver travando porque o Wi-Fi está fraco, reduza a qualidade para **Equilibrada** ou **Baixa**.

## Atualizações

O app se mantém atualizado sozinho. Ao iniciar, ele consulta o GitHub para verificar o número da versão mais recente. Essa verificação não envia nenhum dado da sua conta ou console.

Quando há uma versão mais nova, o app baixa do GitHub, confere o checksum listado pelo GitHub para aquele arquivo, substitui os arquivos e reinicia. Seu pareamento e ajustes continuam intactos. Ele nunca interrompe um jogo: instala logo após abrir o app, ou quando áudio e vídeo estiverem ambos desligados.

Abrir o app enquanto ele atualiza não faz nada: o atualizador o reabre quando terminar. Se a nova versão não iniciar, os arquivos antigos voltam e a versão anterior continua funcionando. Após três tentativas com falha, o app para de instalar aquela versão sozinho, e o botão **Atualizar** na parte inferior permite tentar novamente.

## Relatar um problema

[Abra uma issue](https://github.com/Warhead500metalmonster/ps-stream/issues/new/choose) em turco ou inglês. Informe quando aconteceu e inclua a parte relevante do `log.txt`, se puder. As issues são públicas: nunca compartilhe o `config.ini` (que contém suas chaves de pareamento), senhas, PIN ou dados da conta.

## Limitações conhecidas

- Apenas Windows.
- Acordar o PS5 exige que a opção de ligar pela rede esteja ativada no console, e ainda não foi testado em um console real.
- Apenas rede local.
- O suporte a controles vem desligado por padrão e ainda não foi testado em um console real. Ativá-lo anuncia um controle ao PS5, o que pode desconectar um DualSense ligado a ele. Giroscópio e o restante do touchpad não são suportados.
- O PS5 envia um pouco de vídeo mesmo no modo apenas áudio, então o uso de rede não chega a zero.
- 360p é a menor resolução. Um PS5 recusou 144p nos testes.
- Taxas abaixo de 2 Mbps estão fora do que o chiaki-ng oferece. Se o console recusar uma, o app volta para 2 Mbps.

## O Windows Defender diz que é um trojan

O PS Stream não é assinado digitalmente, porque um certificado de assinatura de código custa dinheiro todos os anos. O Microsoft Defender às vezes supõe que um programa novo sem assinatura é prejudicial e o identifica como algo como `Trojan:Win32/Bearfoos.A!ml`. O `!ml` no final significa que a detecção veio de aprendizado de máquina, não da identificação de um malware conhecido. Todo lançamento é compilado no GitHub a partir do código neste repositório, que você pode ler, e o app verifica toda atualização contra o checksum listado pelo GitHub antes de instalar.

Se o Defender remover o `PS Stream.exe`:

1. Abra **Segurança do Windows > Proteção contra vírus e ameaças > Histórico de proteção**.
2. Abra a entrada do PS Stream, escolha **Ações** e depois **Restaurar** (ou **Permitir no dispositivo**).
3. Se o app ainda não abrir, baixe o zip mais recente em [Lançamentos](../../releases/latest) e extraia sobre a pasta antiga. Seu pareamento e ajustes serão mantidos.

Para ajudar outros usuários, você pode reportar o arquivo como seguro na [página de envio da Microsoft](https://www.microsoft.com/en-us/wdsi/filesubmission): escolha **Home customer** e depois **Incorrectly detected as malware/malicious**.

## É seguro para a minha conta?

Este é um cliente não oficial, e a Sony não oferece suporte a ele. Ele se conecta da mesma forma que outros clientes de Uso remoto de código aberto, como o chiaki-ng, e não modifica seu console nem seus jogos. Não há relatos conhecidos de banimentos causados por isso, mas não é possível garantir risco zero, e o uso de clientes não oficiais pode conflitar com os termos da PlayStation Network. Use por sua conta e risco.

## Compilando a partir do código-fonte

Instale o [MSYS2](https://www.msys2.org/) em `C:\msys64` e instale os pacotes em um terminal MINGW64:

```bash
pacman -S --needed make mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-pkgconf mingw-w64-x86_64-curl mingw-w64-x86_64-json-c mingw-w64-x86_64-libevent mingw-w64-x86_64-miniupnpc mingw-w64-x86_64-openssl mingw-w64-x86_64-opus mingw-w64-x86_64-protobuf mingw-w64-x86_64-python mingw-w64-x86_64-python-protobuf mingw-w64-x86_64-SDL2 mingw-w64-x86_64-ffmpeg mingw-w64-x86_64-speexdsp
```

Com o [Git](https://git-scm.com/) no seu `PATH`, execute `build.cmd`. Ele baixa o chiaki-ng v1.10.0, aplica `patches/chiaki-ps-stream.patch` e compila o app.

Os lançamentos são compilados pelo GitHub Actions a partir do código neste repositório ([`.github/workflows/release.yml`](.github/workflows/release.yml)). Todo push é compilado para verificar se compila corretamente, e enviar uma tag como `v0.1.40` publica essa versão. A tag precisa corresponder a `APP_VERSION` em `src/main.c`, e o arquivo `release-notes/v0.1.40.md` precisa existir.

## Créditos

O PS Stream é construído sobre a biblioteca de Uso remoto do [chiaki-ng](https://github.com/chiaki-ng/chiaki-ng). Também utiliza SDL2, FFmpeg, Opus, OpenSSL, curl e json-c.

## Avisos legais

### Licença

O PS Stream é software livre sob a [GNU Affero General Public License v3 com a exceção OpenSSL](LICENSE), a mesma licença do chiaki-ng. Você pode usar, estudar, compartilhar e modificar. Se compartilhar uma versão modificada, ou executá-la para terceiros pela rede, você deve disponibilizar o código-fonte sob a mesma licença.

### Sem garantia

O PS Stream é fornecido "no estado em que se encontra", sem qualquer garantia, na extensão permitida por lei. Os autores não são responsáveis por quaisquer danos ou perdas decorrentes do uso. As seções 15 e 16 da [licença](LICENSE) contêm os termos completos.

### Marcas registradas

O PS Stream é um projeto independente e não oficial. Não é afiliado, endossado, patrocinado ou aprovado pela Sony Interactive Entertainment. PlayStation, PS5, PlayStation Network, Remote Play e DualSense são marcas comerciais ou registradas da Sony Interactive Entertainment Inc. Xbox é uma marca comercial da Microsoft Corporation. Outros nomes pertencem aos seus respectivos proprietários e são usados apenas para descrever compatibilidade.

### Termos da PlayStation Network

O uso de um cliente não oficial pode violar os Termos de Serviço da PlayStation Network. Você é responsável pelo uso da sua conta. Veja [É seguro para a minha conta?](#-é-seguro-para-a-minha-conta)

### Privacidade

O PS Stream não possui telemetria, anúncios ou rastreamento, e não coleta nenhum dado sobre você.

- **Seu PS5:** o app se comunica com o console apenas pela sua rede local.
- **Sony:** ao parear, você faz login na própria página da Sony no seu navegador, e sua senha vai apenas para a Sony. Para capturar o endereço de redirecionamento da Sony, o app observa a barra de endereços do navegador e a área de transferência até o pareamento terminar, e nada mais. A Sony retorna o ID da sua conta, que o app guarda para conectar.
- **GitHub:** o app consulta o GitHub para obter o número da versão mais recente e baixa atualizações de lá. O GitHub vê seu endereço IP, como qualquer site. Nenhum dado da conta ou do console é enviado.
- **No seu PC:** o endereço do PS5, o ID da sua conta, as chaves de pareamento, seus ajustes e um log ficam armazenados em `%APPDATA%\PSStream`. Eles nunca saem do seu PC. Exclua essa pasta para removê-los.

### Softwares de terceiros

O download inclui bibliotecas sob suas próprias licenças, entre elas FFmpeg (GPL), SDL2 (zlib), OpenSSL (Apache 2.0), Opus (BSD), curl (licença curl) e json-c (MIT). O arquivo `THIRD-PARTY-NOTICES.txt` no download lista cada uma com sua versão, licença e texto completo da licença, além de indicar onde obter o código-fonte.
