CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pedantic -pthread
BIN      := manager worker client
IMG      ?= hscale-app
N        ?= 3

.PHONY: all image up scale down logs clean

all: $(BIN)

manager: manager.cpp common.hpp
	$(CXX) $(CXXFLAGS) -o $@ manager.cpp
worker: worker.cpp common.hpp
	$(CXX) $(CXXFLAGS) -o $@ worker.cpp
client: client.cpp common.hpp
	$(CXX) $(CXXFLAGS) -o $@ client.cpp

image: all
	docker build -t $(IMG) .

up: image
	-docker network create hscale
	docker run -d --name broker --network hscale redis:7-alpine
	docker run -d --name manager --network hscale -e REDIS_HOST=broker \
		-p 8000:8000 $(IMG) manager
	$(MAKE) scale N=$(N)

scale:
	@have=$$(docker ps -aq --filter "name=^worker" | wc -l); \
	for i in $$(seq $$((have+1)) $(N)); do \
		docker run -d --name worker$$i --network hscale \
			-e REDIS_HOST=broker $(IMG) worker; \
	done

down:
	-docker rm -f $$(docker ps -aq --filter "name=^worker")
	-docker rm -f manager broker
	-docker network rm hscale

logs:
	docker logs -f manager

clean:
	rm -f $(BIN)
