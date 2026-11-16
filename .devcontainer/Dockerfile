ARG DOCKER_TAG=latest
FROM espressif/idf:${DOCKER_TAG}

ENV LC_ALL=C.UTF-8
ENV LANG=C.UTF-8

# Install udev rules / extra utilities if needed
RUN apt-get update -y && apt-get install -y \
    udev \
    usbutils \
    && rm -rf /var/lib/apt/lists/*

# Symlink the ESP-IDF python virtual environment to a stable path for VS Code settings
RUN ln -sfn "$(ls -d /opt/esp/python_env/idf*_env | head -n 1)" /opt/esp/python_env/default

# Source ESP-IDF export script silently in interactive shells
RUN echo "source /opt/esp/idf/export.sh > /dev/null 2>&1" >> ~/.bashrc

# Reset base image ENTRYPOINT so the devcontainer stays running in the background
# and does not pollute stdout with the entrypoint banner during server attach
ENTRYPOINT []
CMD [ "/bin/bash" ]
