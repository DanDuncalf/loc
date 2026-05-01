package helpers

import "fmt"

type Config struct {
    Endpoint string
    Timeout  int
    APIKey   string
}

func ProcessRequest(cfg Config, payload []byte) error {
    if err := ValidateToken(cfg.APIKey); err != nil {
        return err
    }
    fmt.Println("Processing request")
    return nil
}

func ValidateToken(token string) error {
    if token == "" {
        return fmt.Errorf("missing token")
    }
    return nil
}

func LogActivity(action string) {
    fmt.Printf("Action: %s\n", action)
}
