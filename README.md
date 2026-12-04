# Browser Arena

![Browser Arena: lower third em HTML com fundo transparente sobre o palco](docs/images/hero.png)

Plugin FFGL para o **Resolume Arena / Avenue** (Windows e macOS) que mostra uma **página web ao vivo** como
fonte de vídeo: sites, overlays HTML (placares, lower thirds, relógios), dashboards, VDO.Ninja, ficheiros HTML
locais, SVG, imagens e PDF.

<p align="center">
  <img src="docs/images/transparency.png" width="49%" alt="Overlay HTML com fundo transparente: canal alfa e resultado na composição">
  <img src="docs/images/dashboard.png" width="49%" alt="Página opaca: contagem decrescente e painel do evento">
</p>

*Todas as imagens foram renderizadas pelo próprio plugin a partir das páginas de demonstração em
[`docs/demo`](docs/demo) (o palco de fundo também é uma página HTML).*

Por dentro usa o **Chromium** (Chromium Embedded Framework) num processo à parte, o *BrowserArenaEngine*, que
desenha a página fora do ecrã e passa as imagens ao plugin por memória partilhada. Se uma página bloquear ou
rebentar, o Resolume continua a funcionar e o motor é reiniciado sozinho.

![Como funciona: página web → Chromium (processo à parte) → memória partilhada → plugin FFGL no Resolume](docs/images/how-it-works.png)

## Instalação

### Windows
1. Feche o Resolume.
2. Descomprima `BrowserArena-Windows.zip` e faça duplo clique em **Instalar.bat**.
   - O motor (Chromium) vai para `%LOCALAPPDATA%\BrowserArena\Engine`.
   - O plugin `BrowserArena.dll` vai para `Documentos\Resolume Arena\Extra Effects`.
3. Abra o Resolume: o plugin aparece em **Sources → Browser Arena**.

Instalação manual: copie a pasta `BrowserArenaEngine` para `%LOCALAPPDATA%\BrowserArena\Engine` (o `.exe` deve
ficar em `...\Engine\BrowserArenaEngine.exe`) e o `BrowserArena.dll` para a sua pasta de plugins do Resolume.
**Não ponha a pasta do motor dentro da pasta de plugins** (o Resolume tentaria carregar as DLLs do Chromium).

### macOS
Há dois pacotes: **AppleSilicon** (M1–M5) e **Intel**. O motor vai dentro do próprio `BrowserArena.bundle`.

1. Feche o Resolume.
2. Descomprima o zip e abra **Instalar.command** (botão direito → *Abrir* da primeira vez).

   Ou no Terminal:
   ```bash
   mkdir -p ~/Documents/"Resolume Arena"/"Extra Effects"
   cp -R BrowserArena.bundle ~/Documents/"Resolume Arena"/"Extra Effects"/
   xattr -dr com.apple.quarantine ~/Documents/"Resolume Arena"/"Extra Effects"/BrowserArena.bundle
   ```
3. Abra o Resolume: **Sources → Browser Arena**.

O plugin não está assinado com um certificado da Apple (só *ad-hoc*). Por isso é preciso remover a quarentena
(`xattr` acima); o instalador faz isso.

Se o plugin não aparecer, junte a pasta `Extra Effects` em **Preferences → Video → Extra Effects**.

## Parâmetros

| Grupo | Parâmetro | O que faz |
|---|---|---|
| Page | **URL** | Endereço da página. Aceita `resolume.com`, `https://…`, `localhost:3000`, `192.168.1.20:8080`, caminhos locais (`C:\Show\index.html`, `/Users/…/index.html`) e `data:` URLs. |
| | **Local File** | Escolher um ficheiro local (HTML, SVG, imagem, WebM, PDF). Tem prioridade sobre o URL; apague-o para voltar ao URL. |
| | **Reload** | Recarrega a página (sem cache). |
| | **Auto Reload** | Recarrega a cada N segundos (0 = desligado). |
| Display | **Resolution** | Tamanho da página: o da composição, metade, 720p, 1080p, 1440p, 4K, vertical, quadrado… |
| | **Fit** | Stretch, Fit (barras), Fill (corta) ou Original size. |
| | **Zoom** | Zoom da página (25 %–400 %). |
| | **Scroll** | Posição vertical (0 % = topo, 100 % = fim). Pode ser animado / ligado a MIDI. |
| | **FPS** | Fotogramas por segundo pedidos ao Chromium (1–60). |
| | **Transparent** | Fundo transparente (para overlays HTML com alpha). |
| | **Sound** | Liga o som da página (desligado por omissão). Sai pela placa de som do sistema, não pelo Resolume. |
| | **Hide Scrollbars** | Esconde as barras de deslocamento. |
| Advanced | **Custom CSS** | CSS injetado na página depois de carregar (ex.: `header{display:none}`). |
| | **JavaScript** | Código executado na página depois de carregar. |
| | **Restart Browser** | Reinicia o motor Chromium. |

Notas:
- Quando o clip não está a tocar, a página continua carregada mas deixa de ser desenhada (poupa CPU/GPU).
- Cookies e sessões ficam guardados (pasta `BrowserArena/Profiles`), por isso logins mantêm-se entre sessões.
- Se a página falhar a carregar, o plugin mostra o erro e volta a tentar a cada 10 segundos.
- Janelas pop-up nunca são abertas: o link abre na própria página.
- Vídeos **H.264/AAC (MP4)** não tocam no Chromium livre (codecs proprietários). YouTube, WebM, VP9 e Opus funcionam.
- Cada instância do plugin tem o seu próprio processo Chromium (várias centenas de MB de memória cada).

## Registos (logs)
- Windows: `%TEMP%\BrowserArena.log`, `%TEMP%\BrowserArenaEngine.log`
- macOS: `~/Library/Logs/BrowserArena.log`, `~/Library/Logs/BrowserArenaEngine.log`

## Compilar

```bash
# Plugin (+ testes)
cmake -S . -B build -DBA_BUILD_TESTS=ON && cmake --build build --config Release

# Motor (descarrega o CEF do CDN oficial e verifica o SHA-1)
python3 tools/fetch_cef.py --platform windows64|macosarm64|macosx64|linux64 --out third_party/cef
cmake -S engine -B build-engine -DCEF_ROOT=third_party/cef [-G Ninja -DCMAKE_BUILD_TYPE=Release]
cmake --build build-engine --config Release
```

O GitHub Actions compila Windows e macOS (arm64 + Intel), corre testes de unidade, um teste ponta a ponta com um
motor falso e outro com o Chromium verdadeiro, e publica as releases quando se cria uma tag `v*`.

Licenças: ver `THIRD_PARTY_NOTICES.md` e `CEF_LICENSE.txt`.
