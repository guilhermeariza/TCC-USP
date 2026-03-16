FROM alpine:latest

# Dependencias de build
RUN apk add --no-cache build-base

WORKDIR /app

# Copiar fontes e Makefile
COPY src/ /app/src/
COPY Makefile /app/

# Diretorio de dados configuravel
ENV DATA_DIR=/data
RUN mkdir -p /data

# Build
RUN make

# Executar benchmark com parametros configuraveis via variaveis de ambiente
CMD ["sh", "-c", "./benchmark -d $DATA_DIR -n ${N_RECORDS:-100000} -w ${WORKLOAD:-all} -o $DATA_DIR/results.csv -t ${N_THREADS:-8}"]
