def calculate_sum(numbers):
    total = 0
    for n in numbers:
        total += n
    return total

def process_data(data):
    if not validate_input(data):
        return None
    result = []
    for item in data:
        result.append(item.upper())
    return result

def validate_input(data):
    return isinstance(data, list) and len(data) > 0

def format_output(result):
    return ", ".join(str(x) for x in result)

class DataProcessor:
    def __init__(self, source):
        self.source = source

    def run(self):
        raw = self.source.fetch()
        return process_data(raw)
