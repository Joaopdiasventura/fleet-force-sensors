# Fleet Force Sensors

**Challenge Sem Parar Empresas — Sprint 2 | Telemetria estruturada e formação do dataset**

Protótipo de telemetria veicular desenvolvido em **C++ para ESP32**, executado no **Wokwi**. O firmware realiza leituras periódicas, identifica cenários operacionais e transmite eventos à API do Fleet Force. A API valida e armazena os dados em **MySQL** e disponibiliza a exportação em **CSV**, destinada à pasta [`data/`](./data/) deste repositório.

O objetivo desta Sprint é transformar as leituras do protótipo em uma base histórica organizada por veículo, sessão de coleta e instante de medição, preparada para cruzamento com os registros financeiros e operacionais da frota.

## Demonstração e projetos

- **Vídeo da Sprint 2:** https://www.youtube.com/watch?v=w0PCHvMDeQA
- **Firmware, circuito e dataset:** https://github.com/Joaopdiasventura/fleet-force-sensors
- **API de ingestão, banco e exportação:** https://github.com/Joaopdiasventura/fleet-force-bff

## O que foi implementado

- Leitura do sensor **MPU6050** (aceleração nos eixos X, Y e Z; velocidade angular no eixo Z).
- Simulação de **posição/progresso de rota** e **velocidade** com dois potenciômetros no Wokwi.
- **Amostragem a cada 500 ms** e envio de um evento consolidado **a cada 5 segundos**.
- Identificação do **veículo** (`vehicle_id`) e da **sessão** (`session_id`).
- Marcação temporal em **milissegundos Unix**, com relógio sincronizado por **NTP**.
- Classificação determinística de eventos de condução e sinais potenciais de ineficiência.
- Envio em **JSON por HTTPS** para o endpoint de ingestão.
- Validação de estrutura e valores pela API, seguida de persistência no **MySQL**.
- Exportação **CSV em streaming**, com filtro opcional por veículo e período.

## Arquitetura

```mermaid
flowchart TD
    P[Potenciômetro de posição — GPIO 34] --> ESP[ESP32 / Wokwi]
    V[Potenciômetro de velocidade — GPIO 35] --> ESP
    M[MPU6050 — I2C GPIO 21/22] --> ESP
    N[NTP — relógio UTC] --> ESP

    ESP -->|Leitura: 500 ms| C[Validação básica e classificação]
    C -->|JSON a cada 5 s / Wi-Fi + HTTPS| API[API NestJS — POST /telemetry-ingestions]
    API --> D[Validação DTO]
    D --> DB[(MySQL — tabela telemetry)]
    DB --> EXP[GET /telemetry-ingestions/export]
    EXP --> CSV[CSV versionado em data/]
    CSV -.-> AI[Próximas Sprints: união com despesas, veículos e modelos de IA]
```

**Fluxo atual:** sensor/simulador → ESP32 → rede → API → banco → exportação CSV. **Integração futura:** associação da telemetria com abastecimentos, manutenções, pedágios, pneus, multas, viagens e cadastros dos veículos para análises de custo e eficiência.

## Como executar no Wokwi

1. Abra o projeto no Visual Studio Code com **PlatformIO** e a extensão **Wokwi Simulator**.
2. Instale as dependências definidas em [`platformio.ini`](./platformio.ini).
3. Utilize o circuito de [`diagram.json`](./diagram.json), com ESP32 DevKit, MPU6050 e dois potenciômetros.
4. Execute a simulação configurada em [`wokwi.toml`](./wokwi.toml) e abra o **Monitor Serial** (115200 baud).
5. Ajuste os potenciômetros para variar a posição e a velocidade; observe os eventos JSON, o cenário identificado e o status HTTP das transmissões.

O código principal está em [`src/main.ino`](./src/main.ino). A URL da API e os identificadores de veículo e sessão estão definidos no início desse arquivo:

```cpp
const char vehicleId[] = "FLEET_FORCE_VEHICLE_01";
const char sessionId[] = "FLEET_FORCE_SESSION_01";
const char apiUrl[] =
    "https://fleet-force-bff.joaopdias.dev.br/telemetry-ingestions";

const unsigned long readingIntervalMs = 500;
const unsigned long telemetryIntervalMs = 5000;
const bool simulateGps = true;
```

> O GPS é **simulado** nesta entrega: o potenciômetro da posição interpola um percurso predefinido, e o da velocidade produz valores entre **0 e 120 km/h**. A alternativa de GPS serial (`NEO_6M`) está prevista no firmware, mas não representa uma medição física nesta demonstração.

## Cenários operacionais

As regras são calculadas no ESP32 para cada atualização de leitura. A classificação utiliza as condições abaixo, na ordem de prioridade definida no firmware:

| Cenário (`scenario`) | Condição | Sinal de custo (`cost_signal`) |
|---|---|---|
| `MARCHA_LENTA_PROLONGADA` | Velocidade ≤ 1 km/h durante pelo menos 60 s | `COMBUSTIVEL_IMPRODUTIVO` |
| `FRENAGEM_BRUSCA` | Veículo em movimento e aceleração X ≤ −3 m/s² | `DESGASTE_FREIOS_E_PNEUS` |
| `CURVA_BRUSCA` | Em movimento, \|aceleração Y\| ≥ 3 m/s² e \|rotação Z\| ≥ 0,5 rad/s | `DESGASTE_PNEUS_E_RISCO` |
| `ACELERACAO_BRUSCA` | Em movimento e aceleração X ≥ 3 m/s² | `AUMENTO_CONSUMO_E_DESGASTE` |
| `EXCESSO_VELOCIDADE` | Em movimento e velocidade > 80 km/h | `AUMENTO_CONSUMO_E_RISCO` |
| `NORMAL` | Nenhuma das condições anteriores | `SEM_INEFICIENCIA` |

O campo `inefficiency` indica **um sinal heurístico**, não uma despesa calculada ou um diagnóstico produzido por IA. A demonstração mais direta no Wokwi compara **condução normal** com **excesso de velocidade**, variando o potenciômetro da velocidade. As demais regras podem ser exercitadas alterando as leituras simuladas do MPU6050 ou mantendo a velocidade baixa pelo período configurado.

## Qualidade e validade das leituras

- O envio é suspenso até existir **sincronização NTP** e um `timestamp_ms` válido; os instantes usam a época Unix, não o tempo desde o boot.
- O modo GPS real verifica a validade e a idade da posição e da velocidade (limite de **5 segundos** para dados recentes). No modo simulado, `location.valid` indica a disponibilidade da simulação, **não a precisão de um GPS físico**.
- Na API, as coordenadas passam por validações de latitude/longitude; a velocidade não pode ser negativa; o progresso de rota deve estar entre **−1 e 100** (−1 indica progresso não disponível no modo GPS real).
- O serviço valida os tipos e valores do DTO e somente confirma sucesso após a persistência no banco de dados.
- O firmware imprime no Monitor Serial o payload, o status HTTP e a resposta da API.

## Payload de telemetria

Exemplo **ilustrativo** do formato enviado pelo ESP32:

```json
{
  "vehicle_id": "FLEET_FORCE_VEHICLE_01",
  "session_id": "FLEET_FORCE_SESSION_01",
  "timestamp_ms": 1796082034993,
  "location": {
    "source": "WOKWI_GPS_SIMULATOR",
    "valid": true,
    "latitude": -23.561392,
    "longitude": -46.645943,
    "speed_kmh": 39.88,
    "route_progress_percent": 24.4
  },
  "imu": {
    "acceleration_x_ms2": 0,
    "acceleration_y_ms2": 0,
    "acceleration_z_ms2": 9.807,
    "rotation_z_rads": 0
  },
  "scenario": "NORMAL",
  "cost_signal": "SEM_INEFICIENCIA",
  "inefficiency": false
}
```

## Dataset CSV

O CSV de entrega deve ser disponibilizado em:

**[`data/fleet-force-telemetry.csv`](./data/fleet-force-telemetry.csv)**

Ele é obtido pelo endpoint de exportação da API, que consulta os registros persistidos, percorre os resultados por **lotes de até 500 registros** e transmite o conteúdo como `text/csv` em UTF-8.

```http
GET https://fleet-force-bff.joaopdias.dev.br/telemetry-ingestions/export
```

Filtros opcionais: `vehicle_id`, `from` e `to`. Os filtros de tempo são inclusivos e expressos em **milissegundos Unix**.

Para exportar e salvar o arquivo no repositório:

```bash
mkdir -p data
curl -fL "https://fleet-force-bff.joaopdias.dev.br/telemetry-ingestions/export?vehicle_id=FLEET_FORCE_VEHICLE_01" \
  -o data/fleet-force-telemetry.csv
```

No PowerShell:

```powershell
New-Item -ItemType Directory -Force data | Out-Null
Invoke-WebRequest `
  -Uri "https://fleet-force-bff.joaopdias.dev.br/telemetry-ingestions/export?vehicle_id=FLEET_FORCE_VEHICLE_01" `
  -OutFile "data/fleet-force-telemetry.csv"
```

**Importante:** antes de finalizar a entrega, confira se o CSV foi exportado com linhas reais da coleta e se está versionado na pasta `data/`. O arquivo não é gerado diretamente pelo ESP32; sua origem é a **exportação da base MySQL** após a ingestão dos eventos.

### Colunas e correspondência com o dispositivo

| Origem | Colunas no CSV |
|---|---|
| Identificação | `id`, `vehicle_id`, `session_id` |
| Tempo | `timestamp_ms`, `created_at`, `updated_at` |
| GPS/localização | `location_source`, `location_valid`, `latitude`, `longitude`, `speed_kmh`, `route_progress_percent` |
| IMU | `acceleration_x_ms2`, `acceleration_y_ms2`, `acceleration_z_ms2`, `rotation_z_rads` |
| Contexto | `scenario`, `cost_signal`, `inefficiency` |

São **19 colunas**. O JSON enviado pelo ESP32 organiza algumas informações em objetos `location` e `imu`; a API as transforma em **colunas planas** da tabela `telemetry` e o exportador preserva essa estrutura no CSV. O `id` e os campos `created_at` e `updated_at` são produzidos pelo banco, não pelo dispositivo.

O par `vehicle_id` + `session_id`, associado a `timestamp_ms`, permite agrupar medições por veículo, campanha de coleta e período. A versão atual configura `session_id` como uma **constante** no firmware: para novas sessões independentes, esse valor precisa ser alterado ou automatizado em uma evolução posterior.

### Estrutura do repositório

```text
fleet-force-sensors/
├── src/
│   └── main.ino          # Firmware ESP32
├── data/
│   └── fleet-force-telemetry.csv  # Dataset exportado para a entrega
├── diagram.json          # Circuito do Wokwi
├── platformio.ini        # Configuração e dependências
├── wokwi.toml            # Simulador
└── README.md
```

## Contribuição para o Challenge

A tabela de telemetria cria a dimensão de **comportamento operacional** que pode ser relacionada, usando a chave do veículo e os instantes das medições, a viagens, motoristas, abastecimentos, gastos com combustível, manutenção, pneus, pedágios e multas. Esse cruzamento permite investigar questões como: aumento de gastos nos períodos de condução agressiva; frequência de marcha lenta por viagem; concentração de eventos por veículo ou intervalo; e oportunidades de redução de desperdícios.

O dataset já prepara variáveis para análises descritivas e futuros modelos externos de IA. **Nesta Sprint não há modelo de IA treinado ou integrado**, nem inferência comprovada de economia financeira: a contribuição entregue é a **coleta estruturada, classificação por regras, persistência e exportação dos dados**.

## Limitações conhecidas

- A posição e a velocidade são **simuladas** no Wokwi; não representam rastreamento de um veículo real.
- O `session_id` está fixo no firmware e não muda automaticamente a cada execução.
- O campo `location_valid` descreve a posição; não existe uma coluna independente de validade do MPU6050 ou da velocidade.
- A comunicação usa HTTPS, mas `client.setInsecure()` **desabilita a validação do certificado TLS** no protótipo. Isso deve ser corrigido antes de qualquer utilização em produção.
- O firmware não implementa uma fila durável para reenvio em caso de perda de conectividade.
- A exportação CSV corresponde aos registros consultados, mas não é um snapshot transacional imutável durante gravações concorrentes.

## Integrantes

| Integrante | RM |
|---|---|
| Gustavo Henrique Lopes Rezende | 574749 |
| João Paulo Dias Ventura | 575184 |
| Ludson Rodrigo Marciano Fernandes | 574997 |
| Rafael Medici | 576249 |
| Vini dos Santos Pereira | 576935 |

**FIAP — Challenge Sem Parar Empresas | Equipe Fleet Force**
