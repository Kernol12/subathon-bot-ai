FROM scratch
COPY . /
ENV LD_LIBRARY_PATH=/opt/subathon/lib:/opt/subathon/qt QT_PLUGIN_PATH=/opt/subathon/plugins
USER 65532:65532
ENTRYPOINT ["/opt/subathon/bin/subathon-server", "check-backup"]
