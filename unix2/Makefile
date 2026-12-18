IMAGE  ?= concurrent-worker
VOLUME ?= shared-data
PREFIX ?= worker
N      ?= 1
NET    ?= none
MOUNT  := type=volume,src=$(VOLUME),dst=/data
FILTER := name=$(PREFIX)

.DEFAULT_GOAL := help
.PHONY: help build volume up down kill logs ps monitor check-empty test clean

define EMPTY_SCRIPT
left=$$(ls -A /data | grep -v '^\.lock$$' || true)
if [ -n "$$left" ]; then
    echo "ОШИБКА: в томе остались файлы:"; echo "$$left"; exit 1
fi
echo "OK: том пуст"
endef
export EMPTY_SCRIPT

help:
	@echo "make build        — собрать образ"
	@echo "make up [N=10]    — запустить N контейнеров"
	@echo "make ps           — список контейнеров"
	@echo "make logs         — логи worker1"
	@echo "make monitor      — содержимое тома в реальном времени"
	@echo "make stats        — потребление ресурсов"
	@echo "make down         — штатная остановка (SIGTERM) и удаление"
	@echo "make check-empty  — проверить, что после down том пуст"
	@echo "make kill         — убить через SIGKILL"
	@echo "make test         — автотест: 1 -> 10 -> 50 -> down -> пустой том"
	@echo "make clean        — удалить контейнеры, том и образ"

build:
	docker build --network=$(NET) -t $(IMAGE) .

volume:
	@docker volume create $(VOLUME) >/dev/null

up: build volume
	@have=$$(docker ps -aq --filter "$(FILTER)" | wc -l); \
	if [ "$(N)" -lt "$$have" ]; then \
	    echo "Контейнеров уже $$have, а N=$(N). Сначала make down."; exit 1; \
	fi; \
	for i in $$(seq $$((have+1)) $(N)); do \
	    docker run -d --name $(PREFIX)$$i --network=$(NET) --mount $(MOUNT) $(IMAGE) >/dev/null || exit 1; \
	done; \
	echo "Работает контейнеров: $$(docker ps -q --filter "$(FILTER)" | wc -l)"

down:
	@ids=$$(docker ps -q --filter "$(FILTER)"); \
	if [ -n "$$ids" ]; then docker stop $$ids >/dev/null; fi; \
	ids=$$(docker ps -aq --filter "$(FILTER)"); \
	if [ -n "$$ids" ]; then docker rm $$ids >/dev/null; fi; \
	echo "Контейнеры штатно остановлены (SIGTERM) и удалены"

kill:
	@ids=$$(docker ps -aq --filter "$(FILTER)"); \
	if [ -n "$$ids" ]; then docker rm -f $$ids >/dev/null; fi; \
	echo "SIGKILL: trap не сработал — файлы-сироты остались в томе"

logs:
	docker logs -f $(PREFIX)1

ps:
	docker ps --filter "$(FILTER)" --format 'table {{.Names}}\t{{.Status}}'

monitor:
	docker run --rm -it --network=$(NET) --mount $(MOUNT) debian:stable-slim sh -c 'while :; do date +%T; ls /data; echo; sleep 1; done'

check-empty:
	@docker run --rm --network=$(NET) --mount $(MOUNT) debian:stable-slim sh -c "$$EMPTY_SCRIPT"

test:
	@$(MAKE) --no-print-directory down
	-docker volume rm $(VOLUME) >/dev/null 2>&1
	@$(MAKE) --no-print-directory volume
	@for n in 1 10 50; do \
	    echo ""; echo "Тест: $$n контейнеров"; \
	    $(MAKE) --no-print-directory up N=$$n || exit 1; \
	    sleep 3; \
	    $(MAKE) --no-print-directory check || exit 1; \
	done
	@$(MAKE) --no-print-directory down
	@$(MAKE) --no-print-directory check-empty

clean: down
	-docker volume rm $(VOLUME)
	-docker rmi $(IMAGE)
