# python-idna, the independent reading of RFC 5892 and of the UTS #46 mapping
# table that check-oracle-idna compares this library's tables with.
#
# Built here because the package carries its own Unicode tables: the version of
# the package decides which Unicode version answers, and no stock image has the
# one that matches tools/ucd/UCD_VERSION. The base is pinned by digest and the
# wheel by SHA-256.
FROM docker.io/library/python@sha256:7bf6c3111fe094f8ee1a1cbcdc63c4cfb345b0e3df42d5aa9a90b3b4b022ab6d

COPY requirements.txt /tmp/requirements.txt
RUN pip install --no-cache-dir --require-hashes --only-binary :all: \
        -r /tmp/requirements.txt \
 && rm /tmp/requirements.txt
