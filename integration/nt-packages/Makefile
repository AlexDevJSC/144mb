.PHONY: all check strict clean
all:
	python3 tools/build.py
check:
	python3 tools/build.py --test
strict:
	python3 tools/build.py --require-all --test
clean:
	rm -rf build
