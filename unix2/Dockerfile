FROM debian:stable-slim

COPY worker.sh /usr/local/bin/worker.sh
RUN chmod 0755 /usr/local/bin/worker.sh

CMD ["/usr/local/bin/worker.sh"]